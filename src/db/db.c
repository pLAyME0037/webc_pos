#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "db.h"
#include "sql.h"
#include "schema.h"
#include "seed.h"

Db_Cfg db_cfg = {0};  // set once in main() (src/webc.c); see db.h
bool WEBC_TRACE_MIGRATION_QUERIES = false;

// Result of checking/applying the migrations history.
typedef enum {
    SCHEMA_OK = 0,            // history matches and all pending migrations are applied
    SCHEMA_ERROR,             // SQL/internal error (nothing was committed)
    SCHEMA_HISTORY_MISMATCH,  // an already-applied migration differs from the
                              // migration files (the history was rewritten)
                              // -> caller may rebuild
} Schema_Status;

static Schema_Status create_schema_status(db_t *db, const char *webc_path);

static Schema_Status create_schema_status(db_t *db, const char *webc_path) {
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

    Schema_Apply_Status st = schema_apply_and_upgrade(db, webc_path);
    if (st == SCHEMA_APPLY_MISMATCH) {
        return_defer(SCHEMA_HISTORY_MISMATCH);
    }
    if (st != SCHEMA_APPLY_OK) {
        return_defer(SCHEMA_ERROR);
    }

    // Phase 4: Layer 2 baseline seeds, then Layer 3 demo + geo when
    // WEBC_DEMO is on - both idempotent, inside this transaction.
    if (!seed_baseline_run(db)) return_defer(SCHEMA_ERROR);
    if (webc_demo_enabled() && !seed_demo_run(db)) return_defer(SCHEMA_ERROR);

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

/* -- schema verification cache --------------------------------------------
 * create_schema_status() reads the whole migration history (2.4 MB of
 * 0009_geo_admin) and runs DDL. Its verdict depends only on (dialect, dsn),
 * so it is computed once per pair per process; every later open of the same
 * database just gets a fresh connection. Without this the pool would check
 * the same history 8 times at startup, and the old per-request open checked
 * it on EVERY request. A database modified by another process mid-run is not
 * re-detected - the same trade-off every migration tool makes. */
typedef struct {
    const Sql_Driver *drv;
    char             *dsn;
} Verified_Db;

static Verified_Db *verified_items = NULL;
static size_t       verified_count = 0;

static bool schema_verified_has(const Sql_Driver *drv, const char *dsn) {
    for (size_t i = 0; i < verified_count; ++i) {
        if (verified_items[i].drv == drv &&
            strcmp(verified_items[i].dsn, dsn) == 0) {
            return true;
        }
    }
    return false;
}

static void schema_verified_add(const Sql_Driver *drv, const char *dsn) {
    Verified_Db *grown = realloc(verified_items,
                                 (verified_count + 1)*sizeof(*verified_items));
    if (!grown) return;
    verified_items = grown;
    char *copy = strdup(dsn);
    if (!copy) return;
    verified_items[verified_count].drv = drv;
    verified_items[verified_count].dsn = copy;
    verified_count += 1;
}

static bool webc_prepare_primary_layout(const char *db_path, bool *symlink_hint);
static void print_symlink_note(void);

static db_t *db_open_checked(const Sql_Driver *drv, const char *dsn,
                             const char *label, bool symlink_hint)
{
    if (!drv) return NULL;
    if (schema_verified_has(drv, dsn)) {
        db_t *db = db_open_driver(drv, dsn);
        if (!db && symlink_hint) print_symlink_note();
        return db;
    }

    bool rebuilt = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        db_t *db = db_open_driver(drv, dsn);
        if (!db) {
            if (symlink_hint) print_symlink_note();
            return NULL;
        }

        Schema_Status status = create_schema_status(db, label);
        if (status == SCHEMA_OK) {
            schema_verified_add(drv, dsn);
            if (rebuilt && drv->restore_backup) {
                const char *bak = db_backup_path(dsn);
                if (!drv->restore_backup(db, bak)) {
                    fprintf(stderr, "ERROR: could not copy the data back from "
                            "%s. Your previous data is still safe there; the "
                            "application continues with an empty schema.\n", bak);
                }
            }
            return db;
        }

        if (status == SCHEMA_HISTORY_MISMATCH && attempt == 0
            && drv->meta.is_file_db && drv->restore_backup) {
            fprintf(stderr, "NOTE: migrations[] history changed. Backing up "
                    "%s to %s and rebuilding the schema...\n",
                    label, db_backup_path(dsn));
            db_close(db);
            if (!db_backup_and_reset(dsn)) return NULL;
            rebuilt = true;
            continue;
        }

        if (status == SCHEMA_HISTORY_MISMATCH) {
            fprintf(stderr, "ERROR: %s: migration history does not match; "
                    "automatic rebuild is not supported by `%s`.\n",
                    label, drv->meta.name);
        }
        db_close(db);
        return NULL;
    }
    return NULL;
}

static db_t *open_webc_db_raw(void) {
    if (!WEBC_DB_PATH || !WEBC_DB_PATH[0]) {
        nob_log(NOB_ERROR, "no database configured - set WEBC_DB or "
                "WEBC_CONNECTION_STRING, or edit WEBC_DEFAULT_DSN in "
                "src/webc.c");
        return NULL;
    }
    const char *dsn = NULL;
    const Sql_Driver *drv = sql_driver_for_dsn(WEBC_DB_PATH, &dsn);
    if (WEBC_DEFAULT_SQL && WEBC_DEFAULT_SQL[0]) {
        const Sql_Driver *pinned = sql_driver_by_name(WEBC_DEFAULT_SQL);
        if (pinned) {
            drv = pinned;
        } else {
            nob_log(NOB_ERROR, "WEBC_DEFAULT_SQL: unknown dialect `%s`; "
                    "falling back to WEBC_DB prefix", WEBC_DEFAULT_SQL);
        }
    }
    bool symlink_hint = false;
    if (drv && drv->meta.is_file_db
            && !webc_prepare_primary_layout(dsn, &symlink_hint)) {
        return NULL;
    }
    return db_open_checked(drv, dsn, WEBC_DB_PATH, symlink_hint);
}

db_t *webc_open_db_spec(const char *spec) {
    if (!spec || !spec[0]) return NULL;
    const char *dsn = NULL;
    const Sql_Driver *drv = sql_driver_for_dsn(spec, &dsn);
    if (dsn == spec && WEBC_DEFAULT_SQL && WEBC_DEFAULT_SQL[0]) {
        const Sql_Driver *pinned = sql_driver_by_name(WEBC_DEFAULT_SQL);
        if (pinned) drv = pinned;
    }
    db_t *db = db_open_checked(drv, dsn, spec, false);
    if (db) db->pool_slot = -1;
    return db;
}
// Legacy file->directory layout dance for the PRIMARY sqlite database (extra
// databases come from webc_open_db_spec(); the sqlite driver creates their
// parent directories itself). Sets *symlink_hint when WEBC_DIR_PATH is a
// symlink, so a later failed open can explain it.
static bool webc_prepare_primary_layout(const char *db_path, bool *symlink_hint) {
    if (!db_path || !db_path[0]) return false;
    int exists = file_exists(WEBC_DIR_PATH);
    if (exists < 0) return false;

    if (!exists) {
        if (!db_mkdir_recursive(WEBC_DIR_PATH)) return false;
        return true;
    }

    File_Type type = get_file_type(WEBC_DIR_PATH);
    if (type < 0) return false;
    switch (type) {
    case FILE_DIRECTORY: break;
    case FILE_REGULAR: {
        nob_log(INFO, "%s is a file! Migrating it to a directory...", WEBC_DIR_PATH);
        const char *webc_tmp_db_path = temp_sprintf("%s.tmp", WEBC_DIR_PATH);
        if (!nob_rename(WEBC_DIR_PATH, webc_tmp_db_path)) return false;
        if (!db_mkdir_recursive(WEBC_DIR_PATH)) return false;
        if (!nob_rename(webc_tmp_db_path, db_path)) return false;
    } break;
    case FILE_SYMLINK: {
        *symlink_hint = true;
    } break;
    case FILE_OTHER: {
        fprintf(stderr, "ERROR: %s is a weird file! We expect it to be a "
                "directory or a regular file in case of a legacy database...\n",
                WEBC_DIR_PATH);
        return false;
    } break;
    }
    return true;
}

static void print_symlink_note(void) {
    if (!WEBC_DIR_PATH || !WEBC_DB_PATH) return;
    fprintf(stderr, "NOTE: Your %s is a symlink! We used to expect this "
            "path to lead to an sqlite3 database file, but at some point "
            "we changed it to a directory. And now the database file is "
            "expected to be at %s. If you are using some clever symlink "
            "setup, please update it accordingly so we could open %s as "
            "the sqlite3 database.\n", WEBC_DIR_PATH, WEBC_DB_PATH, WEBC_DB_PATH);
}

/* -- connection pool (primary database) -----------------------------------
 * LAZY + grow-on-demand: nothing connects at startup (serve.c does not
 * warm the pool - a static file server or `webc help` never touches a
 * database). The first checkout opens connection 1; later checkouts open
 * another slot only when every existing one is genuinely in use, up to
 * DB_POOL_SIZE. Every slot tracks in_use, so a caller never holds two
 * handles, and db_close() releases it (pooled handles carry pool_slot >= 0,
 * so every existing `open_webc_db(); ...; db_close();` call site keeps
 * working unchanged).
 *
 * Release undoes what a request left behind before the next one sees it:
 *   - an open transaction is rolled back (a handler that returned between
 *     BEGIN and COMMIT must not leak its txn onto a shared handle);
 *   - a sqlite connection with a leaked statement is recycled, because a
 *     leaked statement pins a read transaction on a handle others share.
 *
 * The FIRST open failure LATCHES the pool: db_pool_get() returns NULL
 * forever after (one error, no per-request retry storm). A failed GROW
 * later on does not latch - it degrades to a transient, unpooled
 * connection so a burst costs "one connection per request" instead of a
 * 500. One process talks to exactly one server: every slot opens the same
 * primary DSN. */
typedef struct {
    db_t *db;
    bool  in_use;
} Pool_Slot;

static Pool_Slot db_pool[DB_POOL_SIZE];
static int db_pool_index = 0;
static int  db_pool_count = 0;        // slots open so far (lazy: 0 at start)
static bool db_pool_latched = false;  // first open failed -> refuse forever

// The "not pooled" teardown: close the connection and free the handle.
static void db_destroy(db_t *db) {
    if (!db) return;
    if (db->drv && db->drv->close) db->drv->close(db);
    free(db->dsn);
    free(db);
}

// Open one more slot at the next index. False = open failed; the caller
// decides what that means (first ever open -> latch, later grow -> degrade
// to a transient connection).
static bool pool_grow(void) {
    int slot = -1;
    for (int i = 0; i < DB_POOL_SIZE; ++i) {
        if (db_pool[i].db == NULL) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return -1;
    db_t *db = open_webc_db_raw();
    if (!db) {
        fprintf(stderr, "ERROR: Failed to initialize DB pool connection %d\n",
                slot);
        return -1;
    }
    db->pool_slot = db_pool_count;
    db_pool[slot].db = db;
    db_pool[slot].in_use = false;
    if (slot >= db_pool_count) db_pool_count = slot + 1;
    if (slot == 0 && db_pool_count == 1)
    if (db_pool_count == 1) {
        nob_log(NOB_INFO, "DB pool: first connection open (lazy)");
    }
    return slot;
}

// Hand a pooled connection back. Idempotent: releasing a slot that is already
// free (double close) is ignored rather than double-freed.
static void db_pool_release(db_t *db) {
    if (!db || db->pool_slot < 0) return;
    int slot = db->pool_slot;
    if (slot >= DB_POOL_SIZE || db_pool[slot].db != db
        || !db_pool[slot].in_use) {
        return;
    }

    if (db->txn_depth > 0) {
        nob_log(NOB_ERROR, "db_close: %s returned with %d open transaction(s); "
                "rolling back", db->dsn ? db->dsn : "connection", db->txn_depth);
        if (db->drv && db->drv->txn_rollback) db->drv->txn_rollback(db);
        db->txn_depth = 0;
    }

    if (db->conn && db->drv
    &&  db->drv->has_open_stmts
    &&  db->drv->has_open_stmts(db)) {
        // Recycle: sqlite3_close() below becomes close_v2() (a zombie kept
        // alive by the leaked statement), and the slot gets a clean handle
        // with all connection PRAGMAs applied again.
        nob_log(NOB_ERROR, "db_close: leaked statement on %s; recycling the "
                "pooled connection", db->dsn ? db->dsn : "connection");
        db->drv->close(db);
        db->conn = NULL;
        if (db->drv->open(db, db->dsn)) {
            db->txn_depth = 0;
        } else {
            nob_log(NOB_ERROR, "db_close: could not recycle %s (%s); dropping "
                    "the pool slot", db->dsn ? db->dsn : "connection",
                    db->err[0] ? db->err : db->drv->errmsg(db));
            db_destroy(db);
            db_pool[slot] = (Pool_Slot) {0};
            return;
        }
    }

    db_pool[slot].in_use = false;
}

db_t *db_pool_get(void) {
    if (db_pool_latched) return NULL;  // one clean refusal, no storm

    // First use opens connection 1; its failure latches the pool (bad DSN
    // or refused schema: fail once, then every request gets NULL).
    if (db_pool_count == 0 && pool_grow() < 0) {
        db_pool_latched = true;
        return NULL;
    }

    for (int n = 0; n < db_pool_count; ++n) {
        int i = (db_pool_index + n) % db_pool_count;
        if (!db_pool[i].db || db_pool[i].in_use) continue;
        db_pool[i].in_use = true;
        db_pool_index = (i + 1) % db_pool_count;
        return db_pool[i].db;
    }

    int i = pool_grow();
    if (i >= 0) {
        db_pool[i].in_use = true;
        db_pool_index = (i + 1) % db_pool_count;
        return db_pool[i].db;
    }

    // Degraded: a transient connection (pool_slot -1, destroyed by
    // db_close) so a burst costs one connection per request instead of a 500.
    db_t *db = open_webc_db_raw();
    if (db) db->pool_slot = -1;
    return db;
}

db_t *open_webc_db(void) {
    // Pool checkout: call sites keep their `open_webc_db(); ...; db_close();`
    // shape, the pool and the once-per-database schema check are invisible
    // to them. NULL means "the database is unavailable" (serve 500), which
    // every call site already handles.
    return db_pool_get();
}

void db_close(db_t *db) {
    if (!db) return;
    if (db->pool_slot >= 0) {
        db_pool_release(db);
        return;
    }
    db_destroy(db);
}
