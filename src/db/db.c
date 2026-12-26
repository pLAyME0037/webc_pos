#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "db.h"
#include "sql.h"
#include "schema.h"

Db_Id DB_PRIMARY = DB_INVALID_ID;
Db_Id DB_GEO     = DB_INVALID_ID;
bool WEBC_TRACE_MIGRATION_QUERIES = false;

// Result of checking/applying the migrations history.
typedef enum {
    SCHEMA_OK = 0,            // history matches and all pending migrations are applied
    SCHEMA_ERROR,             // SQL/internal error (nothing was committed)
    SCHEMA_HISTORY_MISMATCH,  // an already-applied migration differs from the
                              // migration files (the history was rewritten)
                              // -> caller may rebuild
} Schema_Status;

typedef struct {
    db_t *db;
    bool  in_use;
} Pool_Slot;

typedef struct {
    Db_Spec    spec;
    char      *name_owned;
    char      *dsn_owned;
    char      *default_sql_owned;
    char      *mig_prefix_owned;
    char      *dir_owned;
    Pool_Slot *slots;
    size_t     slot_cap;
    size_t     next_idx;
    bool       verified;
    bool       latched;
} Db_Store;

static Db_Store *g_stores     = NULL;
static size_t    g_store_count = 0;
static size_t    g_store_cap   = 0;

typedef struct {
    const Sql_Driver *drv;
    char             *dsn;
    char             *mig_prefix;
} Verified_Adhoc;

static Verified_Adhoc *adhoc_verified       = NULL;
static size_t          adhoc_verified_count = 0;

static void db_destroy(db_t *db) {
    if (!db) return;
    if (db->txn_depth > 0) {
        nob_log(NOB_ERROR, "db_destroy: %s freed with %d open transaction(s); "
                "rolling back", db->dsn ? db->dsn : "connection", db->txn_depth);
        if (db->drv && db->drv->txn_rollback) db->drv->txn_rollback(db);
        db->txn_depth = 0;
    }
    if (db->open_stmts > 0) {
        nob_log(NOB_ERROR, "db_destroy: %s freed with %d leaked statement(s)",
                db->dsn ? db->dsn : "connection", db->open_stmts);
    }
    if (db->drv && db->drv->close) db->drv->close(db);
    free(db->dsn);
    free(db);
}

/* ---------------------------------------------------------------------------
 * Backup/restore support: when migrations[] history was rewritten we rebuild
 * the database from scratch, but keep the user data:
 *   1. db            -> db.bak     (old file, untouched)
 *   2. fresh db is created and migrated from migrations[]
 *   3. every table/column both databases share is copied from db.bak into
 *      the new schema (db_restore_from_backup)
 * ---------------------------------------------------------------------------
 */
static const char *db_backup_path(const char *path) {
    return temp_sprintf("%s.bak", path);
}

// Moves the current database file out of the way so a fresh one can be
// created. The connection MUST be closed before calling this (so SQLite has
// checkpointed and removed the -wal/-shm files). `path` is the sqlite file of
// the connection being rebuilt - not the process-wide global, so a database
// opened through webc_open_db_spec() rebuilds itself and not the primary one.
static bool db_backup_and_reset(const char *path) {
    const char *bak     = db_backup_path(path);
    const char *wal     = temp_sprintf("%s-wal", path);
    const char *shm     = temp_sprintf("%s-shm", path);
    const char *bak_wal = temp_sprintf("%s.bak-wal", path);
    const char *bak_shm = temp_sprintf("%s.bak-shm", path);

    if (file_exists(bak) > 0 && !delete_file(bak)) return false;
    if (file_exists(bak_wal) > 0 && !delete_file(bak_wal)) return false;
    if (file_exists(bak_shm) > 0 && !delete_file(bak_shm)) return false;

    if (!nob_rename(path, bak)) return false;

    // Leftovers of the renamed file must not be picked up by the new database
    if (file_exists(wal) > 0 && !delete_file(wal)) return false;
    if (file_exists(shm) > 0 && !delete_file(shm)) return false;
    return true;
}

static Schema_Status create_schema_status(db_t *db, const char *webc_path,
                                          const Db_Spec *spec)
{
    Schema_Status result = SCHEMA_OK;
    bool began = false;
    bool fk_off = false;

    if (db->drv && db->drv->set_fk_checks) {
        if (!db->drv->set_fk_checks(db, false)) {
            nob_log(NOB_ERROR, "disabling foreign keys for migrations: %s",
                    db_errmsg(db));
            return_defer(SCHEMA_ERROR);
        }
        fk_off = true;
    }

    if (!sql_txn_begin(db)) return_defer(SCHEMA_ERROR);
    began = true;

    Schema_Apply_Status st = schema_apply_and_upgrade_for(db, webc_path,
                                                          spec->mig_prefix,
                                                          spec->prepare_layout);
    if (st == SCHEMA_APPLY_MISMATCH) {
        return_defer(SCHEMA_HISTORY_MISMATCH);
    }
    if (st != SCHEMA_APPLY_OK) {
        return_defer(SCHEMA_ERROR);
    }
    if (spec->seed && !spec->seed(db, spec->seed_ctx)) {
        return_defer(SCHEMA_ERROR);
    }   

defer:
    if (result == SCHEMA_OK) {
        if (!sql_txn_commit(db)) result = SCHEMA_ERROR;
    } else if (began) {
        sql_txn_rollback(db);
    }
    if (fk_off && db->drv && db->drv->set_fk_checks) {
        db->drv->set_fk_checks(db, true);
    }
    return result;
}

static char *derive_parent_dir(const char *dsn) {
    if (!dsn || !dsn[0]) return strdup(".");
    const char *slash = strrchr(dsn, '/');
    const char *bslash = strrchr(dsn, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    if (!slash || slash == dsn) return strdup(".");
    return strndup(dsn, (size_t) (slash - dsn));
}

static bool prepare_sqlite_layout(const char *dir_path, const char *db_path,
                                  bool *symlink_hint) {
    if (!dir_path || !dir_path[0] || !db_path || !db_path[0]) return false;
    int exists = file_exists(dir_path);
    if (exists < 0) return false;
    if (!exists) return db_mkdir_recursive(dir_path);

    File_Type type = get_file_type(dir_path);
    if (type < 0) return false;
    switch (type) {
    case FILE_DIRECTORY: break;
    case FILE_REGULAR: {
        nob_log(INFO, "%s is a file! Migrating it to a directory...", dir_path);
        const char *tmp_path = temp_sprintf("%s.tmp", dir_path);
        if (!nob_rename(dir_path, tmp_path)) return false;
        if (!db_mkdir_recursive(dir_path)) return false;
        if (!nob_rename(tmp_path, db_path)) return false;
    } break;
    case FILE_SYMLINK: {
        *symlink_hint = true;
    } break;
    case FILE_OTHER: {
        fprintf(stderr, "ERROR: %s is not a directory or regular file\n",
                dir_path);
        return false;
    } break;
    }
    return true;
}

static const Sql_Driver *resolve_driver(const Db_Spec *spec,
                                        const char **out_dsn) {
    const char *dsn = NULL;
    const Sql_Driver *drv = sql_driver_for_dsn(spec->dsn, &dsn);
    if (spec->default_sql && spec->default_sql[0]) {
        const Sql_Driver *pinned = sql_driver_by_name(spec->default_sql);
        if (pinned && dsn == spec->dsn) {
            drv = pinned;
        } else if (!pinned) {
            nob_log(NOB_ERROR, "%s: unknown default_sql `%s`",
                    spec->name ? spec->name : "db", spec->default_sql);
        }
    }
    if (out_dsn) *out_dsn = dsn;
    return drv;
}

static bool apply_access_mode(db_t *db, Db_Access mode) {
    if (!db) return false;
    db->access = mode;
    if (db->drv && db->drv->set_read_only) {
        if (!db->drv->set_read_only(db, mode == DB_ACCESS_RO)) {
            nob_log(NOB_ERROR, "db_acquire: failed to set access mode on %s: %s",
                    db->dsn ? db->dsn : "db", db_errmsg(db));
            return false;
        }
    }
    return true;
}

static void print_symlink_note(const char *dir_path, const char *db_path) {
    if (!dir_path || !db_path) return;
    fprintf(stderr, "NOTE: Your %s is a symlink! We used to expect this "
            "path to lead to an sqlite3 database file, but at some point "
            "we changed it to a directory. And now the database file is "
            "expected to be at %s. If you are using some clever symlink "
            "setup, please update it accordingly so we could open %s as "
            "the sqlite3 database.\n", dir_path, db_path, db_path);
}

static db_t *open_and_verify_spec(const Db_Spec *spec, const char *dir_path,
                                  bool *verified_flag, Db_Access mode) {
    if (!spec || !spec->dsn || !spec->dsn[0]) {
        nob_log(NOB_ERROR, "db store `%s`: no DSN configured",
                spec && spec->name ? spec->name : "?");
        return NULL;
    }
    const char *dsn = NULL;
    const Sql_Driver *drv = resolve_driver(spec, &dsn);
    if (!drv) return NULL;

    bool symlink_hint = false;
    if (spec->prepare_layout && drv->meta.is_file_db && dir_path) {
        if (!prepare_sqlite_layout(dir_path, dsn, &symlink_hint)) return NULL;
    }

    if (verified_flag && *verified_flag) {
        db_t *db = db_open_driver(drv, dsn);
        if (!db && symlink_hint) print_symlink_note(dir_path, dsn);
        if (db && !apply_access_mode(db, mode)) {
            db_destroy(db);
            return NULL;
        }
        return db;
    }

    bool rebuilt = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        db_t *db = db_open_driver(drv, dsn);
        if (!db) {
            if (symlink_hint) print_symlink_note(dir_path, dsn);    
            return NULL;
        }
        db->access = DB_ACCESS_RW; // bootstrap runs RW, mode applied before return

        Schema_Status status = create_schema_status(db, spec->dsn, spec);
        if (status == SCHEMA_OK) {
            if (rebuilt && drv->restore_backup) {
                const char *bak = db_backup_path(dsn);
                if (!drv->restore_backup(db, bak)) {
                    nob_log(NOB_ERROR,
                            "%s: restore from %s failed; aborting (backup intact)",
                            spec->name ? spec->name : spec->dsn, bak);
                    db_destroy(db);
                    return NULL;
                }
            }
            if (verified_flag) *verified_flag = true;
            if (!apply_access_mode(db, mode)) {
                db_destroy(db);
                return NULL;
            }
            return db;
        }

        if (status == SCHEMA_HISTORY_MISMATCH && attempt == 0
            && spec->on_mismatch == DB_MISMATCH_REBUILD_BACKUP
            && drv->meta.is_file_db && drv->restore_backup) {
            fprintf(stderr, "NOTE: %s: migrations history changed. Backing up "
                    "to %s and rebuilding...\n",
                    spec->dsn, db_backup_path(dsn));
            db_destroy(db);
            if (!db_backup_and_reset(dsn)) return NULL;
            rebuilt = true;
            continue;
        }

        if (status == SCHEMA_HISTORY_MISMATCH) {
            fprintf(stderr, "ERROR: %s: migration history mismatch; "
                    "automatic rebuild disabled for `%s`.\n",
                    spec->dsn, spec->name ? spec->name : drv->meta.name);
        }
        db_destroy(db);
        return NULL;
    }
    return NULL;
}

Db_Id db_register(const Db_Spec *spec) {
    if (!spec || !spec->name || !spec->name[0]) return DB_INVALID_ID;
    Db_Id existing = db_find(spec->name);
    if (existing != DB_INVALID_ID) return existing;

    if (g_store_count == g_store_cap) {
        size_t next = g_store_cap ? g_store_cap * 2 : 4;
        Db_Store *grown = realloc(g_stores, next * sizeof(*g_stores));
        if (!grown) return DB_INVALID_ID;
        g_stores = grown;
        g_store_cap = next;
    }
    Db_Store *st = &g_stores[g_store_count];
    memset(st, 0, sizeof(*st));
    st->spec = *spec;
    st->name_owned = strdup(spec->name);
    st->dsn_owned = spec->dsn ? strdup(spec->dsn) : NULL;
    st->default_sql_owned = spec->default_sql ? strdup(spec->default_sql) : NULL;
    st->mig_prefix_owned = spec->mig_prefix ? strdup(spec->mig_prefix) : strdup("");
    if (!st->name_owned || !st->mig_prefix_owned
        || (spec->dsn && !st->dsn_owned)
        || (spec->default_sql && !st->default_sql_owned)) {
        free(st->name_owned);
        free(st->dsn_owned);
        free(st->default_sql_owned);
        free(st->mig_prefix_owned);
        return DB_INVALID_ID;
    }
    st->spec.name = st->name_owned;
    st->spec.dsn = st->dsn_owned;
    st->spec.default_sql = st->default_sql_owned;
    st->spec.mig_prefix = st->mig_prefix_owned;

    if (spec->prepare_layout && st->dsn_owned) {
        const char *raw_dsn = NULL;
        const Sql_Driver *drv = resolve_driver(&st->spec, &raw_dsn);
        if (drv && drv->meta.is_file_db) {
            st->dir_owned = derive_parent_dir(raw_dsn);
            if (!st->dir_owned) {
                free(st->name_owned);
                free(st->dsn_owned);
                free(st->default_sql_owned);
                free(st->mig_prefix_owned);
                return DB_INVALID_ID;
            }
        }
    }
    if (spec->pooled) {
        st->slots = calloc(DB_POOL_SIZE, sizeof(*st->slots));
        if (!st->slots) {
            free(st->dir_owned);
            free(st->name_owned);
            free(st->dsn_owned);
            free(st->default_sql_owned);
            free(st->mig_prefix_owned);
            return DB_INVALID_ID;
        }
        st->slot_cap = DB_POOL_SIZE;
    }
    Db_Id id = (Db_Id) g_store_count++;
    return id;
}

Db_Id db_find(const char *name) {
    if (!name || !name[0]) return DB_INVALID_ID;
    for (size_t i = 0; i < g_store_count; ++i) {
        if (strcmp(g_stores[i].spec.name, name) == 0) return (Db_Id) i;
    }
    return DB_INVALID_ID;
}

static int store_pool_grow(Db_Store *st, Db_Id id, Db_Access mode) {
    int free_idx = -1;
    for (size_t i = 0; i < st->slot_cap; ++i) {
        if (st->slots[i].db == NULL) {
            free_idx = (int) i;
            break;
        }
    }
    if (free_idx < 0) return -1;
    db_t *db = open_and_verify_spec(&st->spec, st->dir_owned, &st->verified, mode);
    if (!db) return -1;
    db->store_id = id;
    db->pool_slot = free_idx;
    st->slots[free_idx].db = db;
    st->slots[free_idx].in_use = false;
    return free_idx;
}

db_t *db_acquire_mode(Db_Id id, Db_Access mode) {
    if (id < 0 || (size_t) id >= g_store_count) {
        nob_log(NOB_ERROR, "db_acquire: invalid store id %d", id);
        return NULL;
    }
    Db_Store *st = &g_stores[id];
    if (st->latched) return NULL;

    if (!st->spec.pooled) {
        db_t *db = open_and_verify_spec(&st->spec, st->dir_owned,
                                        &st->verified, mode);
        if (!db && !st->verified) st->latched = true;
        if (db) {
            db->store_id = id;
            db->pool_slot = -1;
        }
        return db;
    }

    bool any_open = false;
    for (size_t i = 0; i < st->slot_cap; ++i) {
        if (st->slots[i].db) { any_open = true; break; }
    }
    if (!any_open) {
        int slot = store_pool_grow(st, id, mode);
        if (slot < 0) {
            st->latched = true;
            return NULL;
        }
        st->slots[slot].in_use = true;
        st->next_idx = ((size_t) slot + 1) % st->slot_cap;
        return st->slots[slot].db;
    }

    for (size_t n = 0; n < st->slot_cap; ++n) {
        size_t i = (st->next_idx + n) % st->slot_cap;
        if (!st->slots[i].db || st->slots[i].in_use) continue;
        if (!apply_access_mode(st->slots[i].db, mode)) {
            db_destroy(st->slots[i].db);
            st->slots[i] = (Pool_Slot) {0};
            continue;
        }
        st->slots[i].in_use = true;
        st->next_idx = (i + 1) % st->slot_cap;
        return st->slots[i].db;
    }

    int slot = store_pool_grow(st, id, mode);
    if (slot >= 0) {
        st->slots[slot].in_use = true;
        st->next_idx = ((size_t) slot + 1) % st->slot_cap;
        return st->slots[slot].db;
    }

    // Degraded burst fallback: unpooled handle destroyed on db_release()
    db_t *db = open_and_verify_spec(&st->spec, st->dir_owned, &st->verified, mode);
    if (db) {
        db->store_id = id;
        db->pool_slot = -1;
    }
    return db;
}

db_t *db_acquire(Db_Id id) {
    if (id < 0 || (size_t) id >= g_store_count) {
        nob_log(NOB_ERROR, "db_acquire: invalid store id %d", id);
        return NULL;
    }
    return db_acquire_mode(id, g_stores[id].spec.default_access);
}

db_t *db_acquire_spec(const Db_Spec *spec, Db_Access mode) {
    if (!spec || !spec->dsn || !spec->dsn[0]) return NULL;
    const char *dsn = NULL;
    const Sql_Driver *drv = resolve_driver(spec, &dsn);
    if (!drv) return NULL;

    const char *pfx = spec->mig_prefix ? spec->mig_prefix : "";
    bool verified = false;
    for (size_t i = 0; i < adhoc_verified_count; ++i) {
        if (adhoc_verified[i].drv == drv
            && strcmp(adhoc_verified[i].dsn, dsn) == 0
            && strcmp(adhoc_verified[i].mig_prefix, pfx) == 0) {
            verified = true;
            break;
        }
    }
    bool was_verified = verified;
    db_t *db = open_and_verify_spec(spec, NULL, &verified, mode);
    if (db && !was_verified && verified) {
        Verified_Adhoc *grown = realloc(
            adhoc_verified, (adhoc_verified_count + 1) * sizeof(*adhoc_verified));
        if (grown) {
            adhoc_verified = grown;
            adhoc_verified[adhoc_verified_count].drv = drv;
            adhoc_verified[adhoc_verified_count].dsn = strdup(dsn);
            adhoc_verified[adhoc_verified_count].mig_prefix = strdup(pfx);
            adhoc_verified_count += 1;
        }
    }
    if (db) {
        db->store_id = -1;
        db->pool_slot = -1;
    }
    return db;
}

void db_release(db_t *db) {
    if (!db) return;
    if (db->store_id < 0 || db->pool_slot < 0
        || (size_t) db->store_id >= g_store_count) {
        db_destroy(db);
        return;
    }
    Db_Store *st = &g_stores[db->store_id];
    int slot = db->pool_slot;
    if ((size_t) slot >= st->slot_cap || st->slots[slot].db != db
        || !st->slots[slot].in_use) {
        return; // idempotent against double-release
    }

    if (db->txn_depth > 0) {
        nob_log(NOB_ERROR, "db_release: %s returned with %d open transaction(s); "
                "rolling back", db->dsn ? db->dsn : "connection", db->txn_depth);
        if (db->drv && db->drv->txn_rollback) db->drv->txn_rollback(db);
        db->txn_depth = 0;
    }

    bool leaked = db->open_stmts > 0
        || (db->drv && db->drv->has_open_stmts && db->drv->has_open_stmts(db));
    if (leaked) {
        nob_log(NOB_ERROR, "db_release: %d leaked statement(s) on %s; recycling",
                db->open_stmts, db->dsn ? db->dsn : "connection");
        db->drv->close(db);
        db->conn = NULL;
        db->open_stmts = 0;
        if (db->drv->open(db, db->dsn)) {
            db->txn_depth = 0;
        } else {
            nob_log(NOB_ERROR, "db_release: recycle failed on %s; dropping slot",
                    db->dsn ? db->dsn : "connection");
            db_destroy(db);
            st->slots[slot] = (Pool_Slot) {0};
            return;
        }
    }

    if (db->drv && db->drv->set_read_only) {
        db->drv->set_read_only(db, true);
    }
    db->access = DB_ACCESS_RO;
    st->slots[slot].in_use = false;
}

bool db_with_txn(Db_Id id, bool (*fn)(db_t *db, void *ctx), void *ctx) {
    if (!fn) return false;
    db_t *db = db_acquire_mode(id, DB_ACCESS_RW);
    if (!db) return false;
    if (!sql_txn_begin(db)) {
        db_release(db);
        return false;
    }
    bool ok = fn(db, ctx);
    if (ok) ok = sql_txn_commit(db);
    else    sql_txn_rollback(db);
    db_release(db);
    return ok;
}

