#include <stdio.h>
#include <string.h>

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "sqlite3.h"
#include "sql.h"

static bool sqlite_drv_open(db_t *db, const char *dsn) {
    // The db file lives in a directory that may not exist yet.
    const char *slash = strrchr(dsn, '/');
    if (slash && slash != dsn) {
        const char *dir = temp_sprintf("%.*s", (int) (slash - dsn), dsn);
        if (!db_mkdir_recursive(dir)) {
            snprintf(db->err, sizeof(db->err), "cannot create directory %s",
                     dir);
            return false;
        }
    }

    sqlite3 *conn = NULL;
    if (sqlite3_open(dsn, &conn) != SQLITE_OK) {
        snprintf(db->err, sizeof(db->err), "%s",
                 conn ? sqlite3_errmsg(conn) : "sqlite3_open failed");
        if (conn) sqlite3_close(conn);
        return false;
    }
    db->conn = conn;

    // Connection setup: everything SQLite refuses to run inside a transaction
    // lives here, so it is applied on every open - including pooled and
    // recycled connections (this is where open_webc_db()'s old, dead PRAGMA
    // block belongs: it used to run before the connection existed).
    //   journal_mode/synchronous: durability vs speed for a local file
    //   foreign_keys: per-connection, ON for every request-serving handle
    //   cache_size (-2000 = 2000 KB): memory cap for the page cache
    //   temp_store=1 (FILE): temp tables/indices go to disk, not RAM
    //   mmap_size=0: no memory-mapped I/O (avoids SIGBUS on sparse files)
    //   busy_timeout 5000ms: wait instead of failing a write that briefly
    //   collides with another connection's transaction (BEGIN IMMEDIATE
    //   takes the write lock up front - wiki/finance.md section 3)
    if (sqlite3_exec(conn, "PRAGMA journal_mode = WAL;", NULL, NULL, NULL) != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA synchronous = NORMAL;", NULL, NULL, NULL) != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA foreign_keys=ON;", NULL, NULL, NULL) != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA cache_size = -2000;", NULL, NULL, NULL) != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA temp_store = 1;", NULL, NULL, NULL) != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA mmap_size = 0;", NULL, NULL, NULL) != SQLITE_OK
        || sqlite3_busy_timeout(conn, 5000) != SQLITE_OK) {
        snprintf(db->err, sizeof(db->err), "%s", sqlite3_errmsg(conn));
        sqlite3_close(conn);
        db->conn = NULL;
        return false;
    }
    return true;
}

static void sqlite_drv_close(db_t *db) {
    sqlite3 *conn = db->conn;
    if (!conn) return;
    if (sqlite3_close(conn) != SQLITE_OK) {
        // A statement was leaked. Report it, then close_v2() defers the real
        // release until that statement gets finalized.
        snprintf(db->err, sizeof(db->err), "sqlite3_close: %s",
                 sqlite3_errmsg(conn));
        nob_log(NOB_ERROR, "%s", db->err);
        sqlite3_close_v2(conn);
    }
    db->conn = NULL;
}

static bool sqlite_drv_prepare(db_t *db, const char *query, sql_stmt *out) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2((sqlite3 *) db->conn, query, -1, &stmt, NULL)
        != SQLITE_OK) {
        if (stmt) sqlite3_finalize(stmt);  // v2 can leave a partial statement
        out->stmt = NULL;
        return false;
    }
    out->stmt = stmt;
    return true;
}

static Sql_Step sqlite_drv_step(sql_stmt *stmt) {
    switch (sqlite3_step((sqlite3_stmt *) stmt->stmt)) {
    case SQLITE_ROW: return SQL_ROW;
    case SQLITE_DONE: return SQL_DONE;
    default: return SQL_ERROR;  // message read via sqlite_drv_errmsg()
    }
}

static void sqlite_drv_finalize(sql_stmt *stmt) {
    sqlite3_finalize((sqlite3_stmt *) stmt->stmt);
}

static const char *sqlite_drv_column_text(sql_stmt *stmt, int column) {
    return (const char *) sqlite3_column_text((sqlite3_stmt *) stmt->stmt,
                                              column);
}

static long long sqlite_drv_column_int64(sql_stmt *stmt, int column) {
    return (long long) sqlite3_column_int64((sqlite3_stmt *) stmt->stmt,
                                            column);
}

static int sqlite_drv_column_count(sql_stmt *stmt) {
    return sqlite3_column_count((sqlite3_stmt *) stmt->stmt);
}

static const char *sqlite_drv_column_name(sql_stmt *stmt, int column) {
    return sqlite3_column_name((sqlite3_stmt *) stmt->stmt, column);
}

static bool sqlite_drv_bind(sql_stmt *stmt, int index, sql_val value) {
    sqlite3_stmt *st = stmt->stmt;
    int rc;
    switch (value.kind) {
    case SQL_VAL_NIL:
        rc = sqlite3_bind_null(st, index);
        break;
    case SQL_VAL_SV:
        // SQLITE_TRANSIENT copies the bytes: the source String_View often
        // points into the request body, which must not be required to outlive
        // this statement. data is passed through verbatim: a NULL data pointer
        // binds SQL NULL (the old sqlite3_bind_text() behavior the forms rely
        // on for "no file uploaded"), a non-NULL view of length 0 binds "".
        rc = sqlite3_bind_text(st, index, value.sv.data, (int) value.sv.count,
                               SQLITE_TRANSIENT);
        break;
    case SQL_VAL_I:
        rc = sqlite3_bind_int64(st, index, value.i);
        break;
    }
    return rc == SQLITE_OK;
}

static long long sqlite_drv_stmt_changes(sql_stmt *stmt) {
    if (!stmt || !stmt->db || !stmt->db->conn) return -1;
    return sqlite3_changes(stmt->db->conn);
}

static bool sqlite_drv_exec_script(db_t *db, const char *script) {
    char *err = NULL;
    if (sqlite3_exec((sqlite3 *) db->conn, script, NULL, NULL, &err) != SQLITE_OK) {
        snprintf(db->err, sizeof(db->err), "%s", err ? err : "sqlite3_exec failed");
        sqlite3_free(err);
        return false;
    }
    return true;
}

static bool sqlite_drv_txn_begin(db_t *db) {
    // IMMEDIATE (wiki/finance.md section 3): a business event - checkout,
    // POS sale, journal posting - takes the write lock at BEGIN so it can
    // never fail mid-transaction on an SQLITE_BUSY upgrade.
    return sqlite3_exec((sqlite3 *) db->conn, "BEGIN IMMEDIATE;", NULL,
                        NULL, NULL) == SQLITE_OK;
}

static bool sqlite_drv_txn_commit(db_t *db) {
    return sqlite3_exec((sqlite3 *) db->conn, "COMMIT;", NULL, NULL, NULL)
           == SQLITE_OK;
}

static bool sqlite_drv_txn_rollback(db_t *db) {
    return sqlite3_exec((sqlite3 *) db->conn, "ROLLBACK;", NULL, NULL, NULL)
           == SQLITE_OK;
}

static const char *sqlite_drv_errmsg(db_t *db) {
    if (db->conn) return sqlite3_errmsg((sqlite3 *) db->conn);
    return db->err[0] ? db->err : "sqlite: no connection";
}

static bool sqlite_drv_set_fk_checks(db_t *db, bool enabled) {
    if (!db || !db->conn) return false;
    const char *q = enabled ? "PRAGMA foreign_keys=ON;"
                            : "PRAGMA foreign_keys=OFF;";
    if (sqlite3_exec((sqlite3 *) db->conn, q, NULL, NULL, NULL) != SQLITE_OK) {
        snprintf(db->err, sizeof(db->err), "%s",
                 sqlite3_errmsg((sqlite3 *) db->conn));
        return false;
    }
    return true;
}

static bool sqlite_drv_set_read_only(db_t *db, bool read_only) {
    if (!db || !db->conn) return false;
    const char *q = read_only ? "PRAGMA query_only = ON;"
                              : "PRAGMA query_only = OFF;";
    if (sqlite3_exec((sqlite3 *) db->conn, q, NULL, NULL, NULL) != SQLITE_OK) {
        snprintf(db->err, sizeof(db->err), "%s",
                 sqlite3_errmsg((sqlite3 *) db->conn));
        return false;
    }
    return true;
}

static bool sqlite_drv_has_open_stmts(db_t *db) {
    if (!db || !db->conn) return false;
    return sqlite3_next_stmt((sqlite3 *) db->conn, NULL) != NULL;
}

static bool sqlite_str_ieq(const char *a, const char *b) {
    size_t n = strlen(a);
    return n == strlen(b) && sqlite3_strnicmp(a, b, (int) n) == 0;
}

static void sqlite_sb_append_quoted_ident(String_Builder *sb, const char *s) {
    sb_append_cstr(sb, "\"");
    for (; *s; ++s) {
        if (*s == '"') sb_append_cstr(sb, "\"\"");
        else sb_append_buf(sb, s, 1);
    }
    sb_append_cstr(sb, "\"");
}

#define MAX_TABLE_COLS 64
typedef struct {
    char name[128];
} Col_Name;

typedef struct {
    Col_Name items[MAX_TABLE_COLS];
    size_t count;
} Column_List;

static bool sqlite_get_table_columns(sqlite3     *db,
                                     const char  *schema,
                                     const char  *table,
                                     Column_List *out)
{
    bool result        = true;
    sqlite3_stmt *stmt = NULL;
    String_Builder sql = {0};

    out->count = 0;
    sb_append_cstr(&sql, "PRAGMA ");
    sb_append_cstr(&sql, schema);
    sb_append_cstr(&sql, ".table_info(");
    sqlite_sb_append_quoted_ident(&sql, table);
    sb_append_cstr(&sql, ");");
    sb_append_null(&sql);

    if (sqlite3_prepare_v2(db, sql.items, -1, &stmt, NULL) != SQLITE_OK) {
        nob_log(NOB_ERROR, "sqlite_restore: %s", sqlite3_errmsg(db));
        return_defer(false);
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *) sqlite3_column_text(stmt, 1);
        if (out->count >= MAX_TABLE_COLS) {
            fprintf(stderr, "ERROR: table `%s` has more than %d columns, "
                    "cannot restore it automatically\n", table, MAX_TABLE_COLS);
            return_defer(false);
        }
        snprintf(out->items[out->count].name, sizeof(out->items[0].name),
                 "%s", name ? name : "");
        out->count += 1;
    }

defer:
    if (stmt) sqlite3_finalize(stmt);
    sb_free(sql);
    return result;
}

static bool sqlite_restore_from_backup(sqlite3 *db, const char *bak_path) {
    bool result               = true;
    bool attached             = false;
    sqlite3_stmt *tables_stmt = NULL;
    String_Builder sql        = {0};
    char **tables             = NULL;
    size_t tables_count       = 0;
    size_t tables_cap         = 0;

    sb_append_cstr(&sql, "ATTACH DATABASE '");
    for (const char *p = bak_path; *p; ++p) {
        if (*p == '\'') sb_append_cstr(&sql, "''");
        else sb_append_buf(&sql, p, 1);
    }
    sb_append_cstr(&sql, "' AS bak");
    sb_append_null(&sql);

    if (sqlite3_exec(db, sql.items, NULL, NULL, NULL) != SQLITE_OK) {
        nob_log(NOB_ERROR, "sqlite_restore: %s", sqlite3_errmsg(db));
        return_defer(false);
    }
    attached = true;

    if (sqlite3_exec(db, "PRAGMA foreign_keys=OFF;", NULL, NULL, NULL) != SQLITE_OK) {
        nob_log(NOB_ERROR, "sqlite_restore: %s", sqlite3_errmsg(db));
        return_defer(false);
    }

    if (sqlite3_exec(db, "BEGIN;", NULL, NULL, NULL) != SQLITE_OK) {
        nob_log(NOB_ERROR, "sqlite_restore: %s", sqlite3_errmsg(db));
        return_defer(false);
    }

    if (sqlite3_prepare_v2(db,
            "SELECT name FROM bak.sqlite_master WHERE type='table' "
            "AND name NOT LIKE 'sqlite_%' AND name <> 'Migrations' ORDER BY name;",
            -1, &tables_stmt, NULL) != SQLITE_OK) {
        nob_log(NOB_ERROR, "sqlite_restore: %s", sqlite3_errmsg(db));
        return_defer(false);
    }

    int step = SQLITE_ROW;
    while ((step = sqlite3_step(tables_stmt)) == SQLITE_ROW) {
        const char *name = (const char *) sqlite3_column_text(tables_stmt, 0);
        if (!name || !name[0]) continue;
        if (tables_count >= tables_cap) {
            size_t next_cap = 64;
            if (tables_cap != 0) next_cap = tables_cap * 2;
            char **grown = realloc(tables, next_cap * sizeof(*tables));
            if (!grown) {
                fprintf(stderr, "ERROR: out of memory listing backup tables\n");
                return_defer(false);
            }
            tables = grown;
            tables_cap = next_cap;
        }
        char *copy = strdup(name);
        if (!copy) {
            fprintf(stderr, "ERROR: out of memory copying backup table name\n");
            return_defer(false);
        }
        tables[tables_count] = copy;
        tables_count += 1;
    }
    if (step != SQLITE_DONE) {
        nob_log(NOB_ERROR, "sqlite_restore: %s", sqlite3_errmsg(db));
        return_defer(false);
    }
    sqlite3_finalize(tables_stmt);
    tables_stmt = NULL;

    for (size_t i = 0; i < tables_count; ++i) {
        const char *old_name = tables[i];
        Column_List old_cols = {0};
        Column_List new_cols = {0};

        if (!sqlite_get_table_columns(db, "bak", old_name, &old_cols)) return_defer(false);
        if (!sqlite_get_table_columns(db, "main", old_name, &new_cols)) return_defer(false);

        if (new_cols.count == 0) {
            printf("INFO: backup table `%s` has no counterpart in the new "
                   "schema, skipped\n", old_name);
            continue;
        }

        String_Builder cols = {0};
        String_Builder sel = {0};
        size_t shared = 0;
        for (size_t j = 0; j < new_cols.count; ++j) {
            const char *col = new_cols.items[j].name;
            bool exists = false;
            for (size_t k = 0; k < old_cols.count; ++k) {
                if (sqlite_str_ieq(col, old_cols.items[k].name)) {
                    exists = true;
                    break;
                }
            }
            if (!exists) continue;
            if (shared > 0) {
                sb_append_cstr(&cols, ", ");
                sb_append_cstr(&sel, ", ");
            }
            sqlite_sb_append_quoted_ident(&cols, col);
            sqlite_sb_append_quoted_ident(&sel, col);
            shared += 1;
        }

        if (shared == 0) {
            printf("INFO: backup table `%s` shares no columns with the new "
                   "schema, skipped\n", old_name);
            sb_free(cols);
            sb_free(sel);
            continue;
        }

        sql.count = 0;
        sb_append_cstr(&sql, "INSERT OR IGNORE INTO ");
        sqlite_sb_append_quoted_ident(&sql, old_name);
        sb_append_cstr(&sql, " (");
        sb_append_buf(&sql, cols.items, cols.count);
        sb_append_cstr(&sql, ") SELECT ");
        sb_append_buf(&sql, sel.items, sel.count);
        sb_append_cstr(&sql, " FROM bak.");
        sqlite_sb_append_quoted_ident(&sql, old_name);
        sb_append_cstr(&sql, ";");
        sb_append_null(&sql);
        sb_free(cols);
        sb_free(sel);

        if (sqlite3_exec(db, sql.items, NULL, NULL, NULL) != SQLITE_OK) {
            fprintf(stderr, "ERROR: restoring table `%s` failed: %s\n",
                    old_name, sqlite3_errmsg(db));
            return_defer(false);
        }
        printf("INFO: restored %d row(s) into `%s`\n", sqlite3_changes(db), old_name);
    }

    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
        nob_log(NOB_ERROR, "sqlite_restore: %s", sqlite3_errmsg(db));
        return_defer(false);
    }

defer:
    if (tables_stmt) sqlite3_finalize(tables_stmt);
    if (!result) sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    if (attached) sqlite3_exec(db, "DETACH DATABASE bak;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA foreign_keys=ON;", NULL, NULL, NULL);
    for (size_t i = 0; i < tables_count; ++i) free(tables[i]);
    free(tables);
    sb_free(sql);
    return result;
}

static bool sqlite_drv_restore_backup(db_t *db, const char *bak_path) {
    if (!db || !db->conn || !bak_path) return false;
    return sqlite_restore_from_backup((sqlite3 *) db->conn, bak_path);
}
const Sql_Driver drv_sqlite = {
    .meta = {
        .name           = "sqlite", 
        .dsn_prefix     = "sqlite:",
        .is_sql         = true,
        .is_file_db     = true,
        .ph_prefix      = "?",
        .cast_text_type = "TEXT",
        .now_utc        = "strftime('%Y-%m-%dT%H:%M:%fZ', 'now')",
        .now_plus_7d    = "strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '+7 days')",
        .int_div        = "/",
        .is_null_eq     = "IS",
        .insert_ignore  = "INSERT OR IGNORE",
        .on_conflict_ignore = "", 
        .legacy_lang    = SQL_SQLITE,
    },
    .open           = sqlite_drv_open,
    .close          = sqlite_drv_close,
    .prepare        = sqlite_drv_prepare,
    .step           = sqlite_drv_step,
    .finalize       = sqlite_drv_finalize,
    .column_text    = sqlite_drv_column_text,
    .column_int64   = sqlite_drv_column_int64,
    .column_count   = sqlite_drv_column_count,
    .column_name    = sqlite_drv_column_name,
    .bind           = sqlite_drv_bind,
    .stmt_changes   = sqlite_drv_stmt_changes,
    .exec_script    = sqlite_drv_exec_script,
    .txn_begin      = sqlite_drv_txn_begin,
    .txn_commit     = sqlite_drv_txn_commit,
    .txn_rollback   = sqlite_drv_txn_rollback,
    .errmsg         = sqlite_drv_errmsg,
    .set_fk_checks  = sqlite_drv_set_fk_checks,
    .set_read_only  = sqlite_drv_set_read_only,
    .has_open_stmts = sqlite_drv_has_open_stmts,
    .restore_backup = sqlite_drv_restore_backup,
};
