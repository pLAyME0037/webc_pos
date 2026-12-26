#ifndef SRC_DB_SQL_H_
#define SRC_DB_SQL_H_

#include <stdbool.h>
#include "third_party/nob/nob.h"
#include "../core/debug.h"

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
#undef FLD_DATE
#undef FLD_TIME
#define FLD_OPT        (1u << 3)
#define FLD_NONEMPTY   (1u << 4)
#define FLD_DATE       (1u << 5) /* non-empty value must be YYYY-MM-DD */
#define FLD_TIME       (1u << 6) /* non-empty value must be HH:MM (24h) */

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

/* Strict form-value checks shared by SERVE_CREATE/SERVE_UPDATE. Empty
 * optional values are the caller's concern; these only reject malformed
 * non-empty input (400, never a 500 from the driver). Date is the canonical
 * YYYY-MM-DD with a real calendar day; time accepts canonical 24h HH:MM or
 * 12h H:MM / HH:MM AM/PM (canonicalized by the browser helper to HH:MM). */
static inline bool sql_digits_at(String_View sv, size_t at, size_t n, int *out) {
    if (at + n > sv.count) return false;
    int v = 0;
    for (size_t i = 0; i < n; ++i) {
        char c = sv.data[at + i];
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    if (out) *out = v;
    return true;
}

static inline bool sql_valid_date(String_View sv) {
    if (sv.count != 10 || sv.data[4] != '-' || sv.data[7] != '-') return false;
    int y = 0, m = 0, d = 0;
    if (!sql_digits_at(sv, 0, 4, &y)
        || !sql_digits_at(sv, 5, 2, &m)
        || !sql_digits_at(sv, 8, 2, &d)) return false;
    if (y < 1 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    static const int mdays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int maxd = mdays[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) maxd = 29;
    return d <= maxd;
}

// Parse 24h HH:MM or 12h H:MM / HH:MM AM/PM into canonical 24h "HH:MM".
static inline bool sql_canonical_time(String_View sv, char out[6]) {
    while (sv.count > 0 && (sv.data[0] == ' ' || sv.data[0] == '\t')) {
        ++sv.data; --sv.count;
    }
    while (sv.count > 0 && (sv.data[sv.count - 1] == ' '
                            || sv.data[sv.count - 1] == '\t')) {
        --sv.count;
    }
    if (sv.count == 0) return false;
    bool ampm = false;
    bool is_pm = false;
    size_t end = sv.count;
    for (size_t i = 0; i < sv.count; ++i) {
        if (sv.data[i] == ' ') {
            size_t rest = sv.count - i - 1;
            if (rest == 2
                && (sv.data[i + 1] == 'A' || sv.data[i + 1] == 'a'
                    || sv.data[i + 1] == 'P' || sv.data[i + 1] == 'p')
                && (sv.data[i + 2] == 'M' || sv.data[i + 2] == 'm')) {
                ampm = true;
                is_pm = (sv.data[i + 1] == 'P' || sv.data[i + 1] == 'p');
                end = i;
                break;
            }
            return false;
        }
    }
    size_t colon = 0;
    for (size_t i = 0; i < end; ++i) {
        if (sv.data[i] == ':') {
            if (colon != 0) return false;
            colon = i;
        }
    }
    if (colon == 0 || colon + 1 >= end) return false;
    size_t hlen = colon;
    size_t mlen = end - colon - 1;
    if (mlen != 2) return false;
    if (hlen < 1 || hlen > 2) return false;
    int h = 0, m = 0;
    if (!sql_digits_at(sv, 0, hlen, &h)
        || !sql_digits_at(sv, colon + 1, 2, &m)) return false;
    if (m < 0 || m > 59) return false;
    if (ampm) {
        if (h < 1 || h > 12) return false;
        if (is_pm && h != 12) h += 12;
        else if (!is_pm && h == 12) h = 0;
    } else if (h < 0 || h > 23) {
        return false;
    }
    out[0] = (char) ('0' + h / 10);
    out[1] = (char) ('0' + h % 10);
    out[2] = ':';
    out[3] = (char) ('0' + m / 10);
    out[4] = (char) ('0' + m % 10);
    out[5] = '\0';
    return true;
}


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

typedef enum {
    SQL_LIMIT_OFFSET = 0, // LIMIT <limit> OFFSET <offset>
    SQL_OFFSET_FETCH,     // OFFSET <offset> ROWS FETCH NEXT <limit> ROWS ONLY
} Sql_Limit_Style;

typedef struct {
    const char      *name;           // "sqlite", "mysql", "postgres", "oracle", "mssql", "mongodb"
    const char      *dsn_prefix;     // "sqlite:", "mysql:", "postgres:", "oracle:", "mssql:", "mongodb:"
    bool             is_sql;         // true = SQL backend, false = NoSQL/custom backend
    bool             is_file_db;     // true = DSN is a local file path (sqlite)
    Sql_Limit_Style  limit_style;    // pagination clause style
    const char      *ph_prefix;      // "?" / "$" / ":" / "@p"
    const char      *cast_text_type; // CAST(x AS <type>): "CHAR" (mysql), "TEXT" (default)
    const char      *now_utc;            // @NOW_UTC
    const char      *now_plus_7d;        // @NOW_PLUS_7D
    const char      *int_div;            // @DIV
    const char      *is_null_eq;         // @IS_NULL_EQ
    const char      *insert_ignore;      // @INSERT_IGNORE
    const char      *on_conflict_ignore; // @ON_CONFLICT_IGNORE
    sql_lang_t       legacy_lang;    // SQL_SQLITE/MYSQL/POSTGRES for legacy q[] tables
} Sql_Dialect_Meta;

typedef struct {
    const char *col;
    sql_val     val;
} Db_KV;

typedef struct {
    const char *op;  // "=", "!=", "LIKE", ">", "<", ">=", "<=", "IS_NULL", "NOT_NULL"
    const char *col;
    sql_val     val;
} Db_Filter;

typedef struct {
    const char      *table;
    const Db_Filter *filters;
    size_t           filter_count;
    const char      *order_by;
    bool             order_desc;
    size_t           limit;
    size_t           offset;
} Db_Find_Opt;

typedef struct {
    char **values;
    size_t count;
} Db_Row_Vals;

typedef struct {
    Db_Row_Vals *items;
    size_t       count;
    size_t       capacity;
} Db_Rows;

typedef enum {
    DB_ACCESS_RO = 0, // SELECT / WITH only; writes, DDL, and txns blocked
    DB_ACCESS_RW = 1, // read-write DML
} Db_Access;

// Driver vtable: one instance per dialect, chosen at db_open() time. Every
// function behaves the same across dialects or the driver reports failure.
typedef struct {
    Sql_Dialect_Meta meta;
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
    // Affected row count from the most recent DML step; -1 if unavailable.
    long long   (*stmt_changes)(sql_stmt *stmt);
    bool        (*exec_script)(db_t *db, const char *script); // whole script, no params
    bool        (*txn_begin)(db_t *db);
    bool        (*txn_commit)(db_t *db);
    bool        (*txn_rollback)(db_t *db);
    const char *(*errmsg)(db_t *db);

    // Optional connection/pool lifecycle hooks
    bool        (*set_fk_checks)(db_t *db, bool enabled);
    bool        (*set_read_only)(db_t *db, bool read_only);
    bool        (*has_open_stmts)(db_t *db);
    bool        (*restore_backup)(db_t *db, const char *bak_path);

    // Optional DDL / migration hooks (NULL = built-in SQL migration engine)
    bool        (*expand_token)(const char *token, const char *arg, String_Builder *out);
    bool        (*apply_migration)(db_t *db, const char *name, const char *data, size_t len);
    bool        (*migrations_inspect)(db_t *db, bool *has_table, bool *has_query,
                                      bool *has_name, bool *has_sha256);
    bool        (*migrations_record)(db_t *db, const char *name, const char *sha256,
                                     const char *applied_at);
    bool        (*migrations_lookup)(db_t *db, const char *name,
                                     char *sha_out, size_t sha_sz, bool *found);
 
    // Optional structured CRUD hooks (NULL = default built-in SQL path)
    bool        (*crud_insert)(db_t *db, const char *table, const Db_KV *fields, size_t count);
    bool        (*crud_update)(db_t *db, const char *table, const char *id_col, String_View id,
                               const Db_KV *fields, size_t count);
    bool        (*crud_delete)(db_t *db, const char *table, const char *id_col, String_View id);
    bool        (*crud_count)(db_t *db, const Db_Find_Opt *spec, size_t *out);
    bool        (*crud_find)(db_t *db, const Db_Find_Opt *spec,
                             const char *const *select_cols, size_t select_count,
                             Db_Rows *out);
} Sql_Driver;

bool              sql_register_driver(const Sql_Driver *drv);
const Sql_Driver *sql_driver_by_name(const char *name);
const Sql_Driver *sql_driver_for_dsn(const char *spec, const char **out_dsn);
db_t             *db_open_driver(const Sql_Driver *drv, const char *dsn);
char             *sql_rewrite_query(const Sql_Driver *drv, const char *query);

bool db_crud_insert(db_t *db, const char *table, const Db_KV *fields, size_t count);
bool db_crud_update(db_t *db, const char *table, const char *id_col, String_View id,
                    const Db_KV *fields, size_t count);
bool db_crud_delete(db_t *db, const char *table, const char *id_col, String_View id);
bool db_crud_count(db_t *db, const Db_Find_Opt *spec, size_t *out);
bool db_crud_find(db_t *db, const Db_Find_Opt *spec,
                  const char *const *select_cols, size_t select_count,
                  Db_Rows *out);
void db_rows_free(Db_Rows *rows);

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
    int               open_stmts; // active prepared statements (all drivers)
    Db_Access         access;     // enforced mode for this checkout
    int               store_id;   // registered Db_Id, or -1 if unpooled spec
    int               pool_slot; // index into the primary pool, -1 when the
                                 // connection is not pooled (spec opens and
                                 // the transient fallback). db_close() uses
                                 // it to release instead of destroying.
};

struct sql_stmt {
    db_t *db;
    void *stmt;                  // driver-private statement
    int   next_bind;               // auto-incremented 1-based slot for sql_bind_next
};

/* -- lifecycle ------------------------------------------------------------
 * dsn: file path for sqlite (mysql/pg connection strings come with their
 * drivers). db is heap-allocated; db_close() closes the connection and frees
 * it. The dsn is copied into db->dsn (it outlives the caller's buffer).
 * Returns NULL on failure (message already logged). */
db_t       *db_open(sql_lang_t lang, const char *dsn);
const char *db_errmsg(db_t *db);
bool        sql_query_is_read_only(const char *query);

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

static inline void sql_debug_log_prepare(const db_t *db, const char *q) {
    char   snippet[224];
    size_t n = 0;
    const size_t max = sizeof(snippet) - 4; // room for "...\0"
    for (const char *p = q ? q : ""; *p && n < max; ++p) {
        char c = *p;
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        snippet[n++] = c;
    }
    if (q && q[n] != '\0') {
        snippet[n++] = '.';
        snippet[n++] = '.';
        snippet[n++] = '.';
    }
    snippet[n] = '\0';
    webc_debug_log("sql prepare [%s]: %s",
                   db->drv->meta.name ? db->drv->meta.name : "?",
                   n ? snippet : "(empty)");
}

static inline bool sql_prepare(db_t *db, const char *query, sql_stmt *out) {
    if (!db || !db->drv || !out) return false;
    out->db = db;
    out->stmt = NULL;
    out->next_bind = 0;
    char *rewritten = sql_rewrite_query(db->drv, query);
    const char *q = rewritten;
    if (!q) q = query;
    if (db->access == DB_ACCESS_RO && !sql_query_is_read_only(q)) {
        snprintf(db->err, sizeof(db->err),
                 "write/DDL query blocked on read-only DB handle");
        nob_log(NOB_ERROR, "sql_prepare [%s]: %s: %s",
                db->drv->meta.name ? db->drv->meta.name : "?",
                db->err, q);
        free(rewritten);
        return false;
    }
    if (webc_debug_enabled(WEBC_DEBUG_TOPIC_SQL)) {
        sql_debug_log_prepare(db, q);
    }
    bool ok = db->drv->prepare(db, q, out);
    if (ok) {
        db->open_stmts += 1;
    } else {
        nob_log(NOB_ERROR, "sql_prepare: %s: %s", q, db_errmsg(db));
    }
    free(rewritten);
    return ok;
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
    if (stmt->db->open_stmts > 0) stmt->db->open_stmts -= 1;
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

static inline long long sql_stmt_changes(sql_stmt *stmt) {
    if (!stmt || !stmt->db || !stmt->db->drv || !stmt->stmt) return -1;
    if (!stmt->db->drv->stmt_changes) return -1;
    return stmt->db->drv->stmt_changes(stmt);
}

static inline bool sql_exec_script(db_t *db, const char *script) {
    if (!db || !db->drv || !script) return false;
    if (db->access == DB_ACCESS_RO) {
        snprintf(db->err, sizeof(db->err),
                 "sql_exec_script blocked on read-only DB handle");
        nob_log(NOB_ERROR, "sql_exec_script: %s", db->err);
        return false;
    }
    if (!db->drv->exec_script(db, script)) {
        nob_log(NOB_ERROR, "sql_exec_script: %s", db_errmsg(db));
        return false;
    }
    return true;
}

static inline bool sql_txn_begin(db_t *db) {
    if (!db || !db->drv) return false;
    if (db->access == DB_ACCESS_RO) {
        snprintf(db->err, sizeof(db->err),
                 "sql_txn_begin blocked on read-only DB handle");
        nob_log(NOB_ERROR, "sql_txn_begin: %s", db->err);
        return false;
    }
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
