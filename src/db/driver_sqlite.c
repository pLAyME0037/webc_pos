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
    if (sqlite3_exec(conn, "PRAGMA journal_mode = WAL;", NULL, NULL, NULL)
            != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA synchronous = NORMAL;", NULL, NULL, NULL)
            != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA foreign_keys=ON;", NULL, NULL, NULL)
            != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA cache_size = -2000;", NULL, NULL, NULL)
            != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA temp_store = 1;", NULL, NULL, NULL)
            != SQLITE_OK
        || sqlite3_exec(conn, "PRAGMA mmap_size = 0;", NULL, NULL, NULL)
            != SQLITE_OK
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
    case SQLITE_ROW:
        return SQL_ROW;
    case SQLITE_DONE:
        return SQL_DONE;
    default:
        return SQL_ERROR;  // message read via sqlite_drv_errmsg()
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

static bool sqlite_drv_exec_script(db_t *db, const char *script) {
    char *err = NULL;
    if (sqlite3_exec((sqlite3 *) db->conn, script, NULL, NULL, &err)
        != SQLITE_OK) {
        snprintf(db->err, sizeof(db->err), "%s",
                 err ? err : "sqlite3_exec failed");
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

const Sql_Driver drv_sqlite = {
    .open         = sqlite_drv_open,
    .close        = sqlite_drv_close,
    .prepare      = sqlite_drv_prepare,
    .step         = sqlite_drv_step,
    .finalize     = sqlite_drv_finalize,
    .column_text  = sqlite_drv_column_text,
    .column_int64 = sqlite_drv_column_int64,
    .column_count = sqlite_drv_column_count,
    .column_name  = sqlite_drv_column_name,
    .bind         = sqlite_drv_bind,
    .exec_script  = sqlite_drv_exec_script,
    .txn_begin    = sqlite_drv_txn_begin,
    .txn_commit   = sqlite_drv_txn_commit,
    .txn_rollback = sqlite_drv_txn_rollback,
    .errmsg       = sqlite_drv_errmsg,
};
