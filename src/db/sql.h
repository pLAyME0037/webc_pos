#ifndef SRC_DB_SQL_H_
#define SRC_DB_SQL_H_

#include <stdbool.h>
#include "third_party/nob/nob.h"

/* Portable statement layer.
 *
 * One code path for every dialect: prepare/bind/step/columns are identical,
 * only the SQL *text* differs. Call sites pick text with a per-function
 * dialect table indexed by `db->lang`:
 *
 *     static const char *const q[SQL_LANG_COUNT] = {
 *         [SQL_SQLITE]  = "INSERT OR REPLACE INTO ...",
 *         [SQL_MYSQL]   = "INSERT ... ON DUPLICATE KEY UPDATE ...",
 *         [SQL_POSTGRES]= "INSERT ... ON CONFLICT ...",
 *     };
 *     sql_prepare(db, q[db->lang], &stmt);
 */

typedef enum {
    SQL_SQLITE = 0,
    SQL_MYSQL,
    SQL_POSTGRES,
    SQL_LANG_COUNT,
} sql_lang_t;

// Result of sql_step().
typedef enum {
    SQL_ERROR = -1,
    SQL_DONE = 0,
    SQL_ROW = 1,
} Sql_Step;

// Value handed to sql_bind(): placeholders are positional, indexes are
// 1-based in every dialect. SQL_NIL binds SQL NULL. SQL_SV binds text -
// except a view with data == NULL, which also binds SQL NULL (mirrors
// sqlite3_bind_text and keeps the form handlers' NULL-vs-"" distinction).
typedef enum {
    SQL_VAL_NIL,
    SQL_VAL_SV,
    SQL_VAL_I,
} Sql_Val_Kind;

typedef struct {
    Sql_Val_Kind kind;
    String_View  sv;  // SQL_VAL_SV
    long long    i;   // SQL_VAL_I
} sql_val;

#define SQL_SV(x) ((sql_val) { .kind = SQL_VAL_SV, .sv = (x) })
#define SQL_I(x)  ((sql_val) { .kind = SQL_VAL_I, .i = (long long) (x) })
#define SQL_NIL() ((sql_val) { .kind = SQL_VAL_NIL })

/* -- form-field declarator ------------------------------------------------
 * One Sql_Fields table per form feeds extraction (SERVE_EXTRACT_FIELDS),
 * the INSERT bind conversion (sql_field_val) and the error label (name).
 *
 *     enum { PRD_NAME, PRD_SKU, PRD_COUNT };
 *     static const Sql_Fields prd_fields = SQL_FIELDS_INIT(
 *         [PRD_NAME] = { "name", SQLF_TEXT },
 *         [PRD_SKU]  = { "sku",  FLD_OPT|SQLF_NULL_EMPTY },
 *     );
 *
 * values[] inside create/update functions is filled in table order, so
 * values[PRD_SKU] is correct even when the SQL placeholder order differs. */

// Value conversions for form fields. INSERT binds go through the table's
// .conv; an UPDATE binds raw text when its SQL carries
// COALESCE(NULLIF(?,''), col) and calls these directly when it does not
// (7 modules rely on that - check the SQL text before "simplifying").
static inline sql_val sql_text(String_View sv) {
    return SQL_SV(sv);  // data NULL -> SQL NULL, "" stays ""
}

static inline sql_val sql_null_if_empty(String_View sv) {
   if (sv.count != 0) {
       return SQL_SV(sv);
   }
   return SQL_NIL();
}

static inline sql_val sql_int_if_empty(String_View sv) {
     if (!sv.count) return SQL_I(0);
    if (sv.count >= 32) return SQL_I(0);
    char buf[32];
    memcpy(buf, sv.data, sv.count);
    buf[sv.count] = '\0';
    errno = 0;
    char *end = NULL;
     // strtoll -> SQL_I, not SQL_SV: postgres resolves the parameter type
     // from the target column and rejects a text value on INTEGER.
    long long v = strtoll(buf, &end, 10);
    if (errno == ERANGE || end == buf || *end != '\0') return SQL_I(0);
    return SQL_I(v);
 }

// For UPDATE of integer/bigint columns paired with COALESCE(?, col):
// empty or non-integer binds SQL NULL so the existing column value stays.
static inline sql_val sql_null_or_int(String_View sv) {
    if (!sv.count) return SQL_NIL();
    if (sv.count >= 32) return SQL_NIL();
    char buf[32];
    memcpy(buf, sv.data, sv.count);
    buf[sv.count] = '\0';
    errno = 0;
    char *end = NULL;
    long long v = strtoll(buf, &end, 10);
    if (errno == ERANGE || end == buf || *end != '\0') return SQL_NIL();
    return SQL_I(v);
}

typedef enum {
    SQLF_TEXT       = 0, // sql_text: NULL data -> SQL NULL, "" stays ""
    SQLF_NULL_EMPTY = 1, // sql_null_if_empty: "" -> SQL NULL
    SQLF_INT0       = 2, // sql_int_if_empty: "" -> SQL_I(0), else strtoll
    SQLF_INT_NULL   = 3, // sql_null_or_int: "" -> SQL NULL, else strtoll
} Sql_Fld_Kind;

#define SQLF_KIND_MASK 0x07u
#undef FLD_OPT
#undef FLD_NONEMPTY
#define FLD_OPT        (1u << 3)
#define FLD_NONEMPTY   (1u << 4)

typedef struct {
    const char   *name;   // form key + error label
    unsigned      flags;
} Sql_Field;

typedef struct {
   const Sql_Field *items;
   size_t           count;
} Sql_Fields;

#define SQL_FIELDS_INIT(...) {                                                \
    .items = (const Sql_Field[]) { __VA_ARGS__ },                             \
    .count = sizeof((const Sql_Field[]) { __VA_ARGS__ }) / sizeof(Sql_Field), \
}
#define SQL_FIELDS(...) ((Sql_Fields) SQL_FIELDS_INIT(__VA_ARGS__))

static inline sql_val sql_field_val(const Sql_Field *f, String_View sv) {
   switch ((Sql_Fld_Kind) (f->flags & SQLF_KIND_MASK)) {
   case SQLF_TEXT:       return sql_text(sv);
   case SQLF_NULL_EMPTY: return sql_null_if_empty(sv);
   case SQLF_INT0:       return sql_int_if_empty(sv);
   case SQLF_INT_NULL:   return sql_null_or_int(sv);
   }
   return sql_text(sv);
}
typedef struct db_t     db_t;
typedef struct sql_stmt sql_stmt;

// Driver vtable: one instance per dialect, chosen at db_open() time. Every
// function behaves the same across dialects or the driver reports failure.
typedef struct {
    bool        (*open)(db_t *db, const char *dsn);
    void        (*close)(db_t *db);
    bool        (*prepare)(db_t *db, const char *query, sql_stmt *out);
    Sql_Step    (*step)(sql_stmt *stmt);
    void        (*finalize)(sql_stmt *stmt);
    // NULL means SQL NULL. The pointer is valid only until the next
    // step()/finalize() on the same statement - copy it (temp_strdup) before
    // storing a row beyond that point.
    const char *(*column_text)(sql_stmt *stmt, int column);
    long long   (*column_int64)(sql_stmt *stmt, int column);
    int         (*column_count)(sql_stmt *stmt);
    // Result column label (audit snapshots). Pointer valid until the next
    // step()/finalize() on the same statement.
    const char *(*column_name)(sql_stmt *stmt, int column);
    bool        (*bind)(sql_stmt *stmt, int index /* 1-based */, sql_val value);
    bool        (*exec_script)(db_t *db, const char *script); // whole script, no params
    bool        (*txn_begin)(db_t *db);
    bool        (*txn_commit)(db_t *db);
    bool        (*txn_rollback)(db_t *db);
    const char *(*errmsg)(db_t *db);
} Sql_Driver;

struct db_t {
    sql_lang_t        lang;
    const Sql_Driver *drv;
    void             *conn;      // driver-private connection (sqlite3*, ...)
    char              err[256];  // fallback message while conn is unavailable

    // Owned copy of the dsn this connection was opened with: sqlite paths are
    // what the backup/restore path renames, and every error message that
    // names the database uses it instead of the process-wide global (so a
    // second connection opened through webc_open_db_spec() reports its own
    // database, not the primary one).
    char             *dsn;
    int               txn_depth; // open transactions on this connection
    int               pool_slot; // index into the primary pool, -1 when the
                                 // connection is not pooled (spec opens and
                                 // the transient fallback). db_close() uses
                                 // it to release instead of destroying.
};

struct sql_stmt {
    db_t *db;
    void *stmt;                  // driver-private statement
    int next_bind;               // auto-incremented 1-based slot for sql_bind_next
};

/* -- lifecycle ------------------------------------------------------------
 * dsn: file path for sqlite (mysql/pg connection strings come with their
 * drivers). db is heap-allocated; db_close() closes the connection and frees
 * it. The dsn is copied into db->dsn (it outlives the caller's buffer).
 * Returns NULL on failure (message already logged). */
db_t       *db_open(sql_lang_t lang, const char *dsn);
void        db_close(db_t *db);
const char *db_errmsg(db_t *db);

// True when a driver error message captured right after a failed statement
// is a UNIQUE/primary-key rejection (sqlite: "UNIQUE constraint failed:
// table.column", mysql: "Duplicate entry ... for key ...", postgres:
// "duplicate key value violates unique constraint ..."). Read the message
// (and call this) BEFORE sql_txn_rollback: a successful rollback resets the
// connection's last-error state on sqlite/mysql.
bool db_msg_is_unique(const char *msg);

const Sql_Driver *sql_driver_for(sql_lang_t lang); // NULL when not built

// Creates `path` and every missing parent directory (mkdir(2) is not
// recursive). Shared by drivers and the legacy open path.
bool db_mkdir_recursive(const char *path);

/* -- statements ----------------------------------------------------------- */

static inline bool sql_prepare(db_t *db, const char *query, sql_stmt *out) {
    if (!db || !db->drv || !out) return false;
    out->db = db;
    out->stmt = NULL;
    out->next_bind = 0;
    if (!db->drv->prepare(db, query, out)) {
        nob_log(NOB_ERROR, "sql_prepare: %s: %s", query, db_errmsg(db));
        return false;
    }
    return true;
}

bool sql_exec_v(db_t *db, const char *query, const sql_val *args, size_t nargs);
bool sql_exec_fields(db_t *db, const char *query, const Sql_Fields *f,
                     const String_View *vals, size_t nvals);
bool sql_prepare_bind_v(db_t *db, const char *query, sql_stmt *out,
                        const sql_val *args, size_t nargs);

#define sql_exec0(db, q) sql_exec_v((db), (q), NULL, 0)
#define sql_exec(db, q, ...)                                                  \
    sql_exec_v((db), (q), (const sql_val[]) { __VA_ARGS__ },                  \
               sizeof((const sql_val[]) { __VA_ARGS__ }) / sizeof(sql_val))

#define sql_prepare_bind(db, q, out, ...)                                     \
    sql_prepare_bind_v((db), (q), (out), (const sql_val[]) { __VA_ARGS__ },   \
                       sizeof((const sql_val[]) { __VA_ARGS__ }) / sizeof(sql_val))

static inline Sql_Step sql_step(sql_stmt *stmt) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return SQL_ERROR;
    return stmt->db->drv->step(stmt);
}

static inline void sql_finalize(sql_stmt *stmt) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return;
    stmt->db->drv->finalize(stmt);
    stmt->stmt = NULL;
}

static inline const char *sql_column_text(sql_stmt *stmt, int column) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return NULL;
    return stmt->db->drv->column_text(stmt, column);
}

static inline long long sql_column_int64(sql_stmt *stmt, int column) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return 0;
    return stmt->db->drv->column_int64(stmt, column);
}

static inline int sql_column_count(sql_stmt *stmt) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return 0;
    return stmt->db->drv->column_count(stmt);
}

static inline const char *sql_column_name(sql_stmt *stmt, int column) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return NULL;
    if (!stmt->db->drv->column_name) return NULL;
    return stmt->db->drv->column_name(stmt, column);
}

// Short aliases (what call-site loops read best).
#define sql_col_text(stmt, column)  sql_column_text((stmt), (column))
#define sql_col_int64(stmt, column) sql_column_int64((stmt), (column))
#define sql_col_count(stmt)         sql_column_count(stmt)

static inline bool sql_bind(sql_stmt *stmt, int index, sql_val value) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return false;
    if (index < 1) return false;
    if (!stmt->db->drv->bind(stmt, index, value)) {
        nob_log(NOB_ERROR, "sql_bind[%d]: %s", index, db_errmsg(stmt->db));
        return false;
    }
    return true;
}

static inline bool sql_bind_next(sql_stmt *stmt, sql_val value) {
    if (!stmt) return false;
    stmt->next_bind += 1;
    return sql_bind(stmt, stmt->next_bind, value);
}

// Steps a statement that must produce no rows (INSERT/UPDATE/DELETE/DDL).
static inline bool sql_final_step(sql_stmt *stmt) {
    Sql_Step rc = sql_step(stmt);
    if (rc == SQL_DONE) return true;
    nob_log(NOB_ERROR, "sql_final_step: %s",
            rc == SQL_ERROR ? db_errmsg(stmt->db) : "unexpected row");
    return false;
}

static inline bool sql_exec_script(db_t *db, const char *script) {
    if (!db || !db->drv || !script) return false;
    if (!db->drv->exec_script(db, script)) {
        nob_log(NOB_ERROR, "sql_exec_script: %s", db_errmsg(db));
        return false;
    }
    return true;
}

static inline bool sql_txn_begin(db_t *db) {
    if (!db || !db->drv) return false;
    if (!db->drv->txn_begin(db)) {
        nob_log(NOB_ERROR, "sql_txn_begin: %s", db_errmsg(db));
        return false;
    }
    db->txn_depth += 1;
    return true;
}

static inline bool sql_txn_commit(db_t *db) {
    if (!db || !db->drv) return false;
    if (!db->drv->txn_commit(db)) {
        nob_log(NOB_ERROR, "sql_txn_commit: %s", db_errmsg(db));
        return false;
    }
    if (db->txn_depth > 0) db->txn_depth -= 1;
    return true;
}

static inline bool sql_txn_rollback(db_t *db) {
    if (!db || !db->drv) return false;
    if (!db->drv->txn_rollback(db)) {
        nob_log(NOB_ERROR, "sql_txn_rollback: %s", db_errmsg(db));
        return false;
    }
    if (db->txn_depth > 0) db->txn_depth -= 1;
    return true;
}

#endif  // SRC_DB_SQL_H_
