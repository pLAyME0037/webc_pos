#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include <sys/stat.h>
#include <sys/types.h>

/* we_mkdir(): mkdir takes a mode on POSIX and none on Windows. */
#include "src/platform/platform.h"

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "sql.h"

extern const Sql_Driver drv_sqlite;
extern const Sql_Driver drv_mysql;
extern const Sql_Driver drv_postgres;


#define SQL_MAX_DRIVERS 16
static const Sql_Driver *g_drivers[SQL_MAX_DRIVERS];
static size_t g_driver_count = 0;
static bool g_drivers_seeded = false;

bool sql_exec_v(db_t *db, const char *query, const sql_val *args, size_t nargs) {
    if (!db || !query) return false;
    sql_stmt stmt = {0};
    if (!sql_prepare(db, query, &stmt)) return false;
    bool ok = true;
    for (size_t i = 0; i < nargs; ++i) {
        if (!sql_bind_next(&stmt, args[i])) {
            ok = false;
            break;
        }
    }
    if (ok && !sql_final_step(&stmt)) {
        ok = false;
    }
    sql_finalize(&stmt);
    return ok;
}

static void sql_drivers_seed_builtins(void) {
    if (g_drivers_seeded) return;
    g_drivers_seeded = true;
    sql_register_driver(&drv_sqlite);
    sql_register_driver(&drv_mysql);
    sql_register_driver(&drv_postgres);
}

bool sql_register_driver(const Sql_Driver *drv) {
    if (!drv || !drv->meta.name || !drv->meta.name[0]) return false;
    sql_drivers_seed_builtins();
    for (size_t i = 0; i < g_driver_count; ++i) {
        if (strcmp(g_drivers[i]->meta.name, drv->meta.name) == 0) {
            g_drivers[i] = drv;
            return true;
        }
    }
    if (g_driver_count >= SQL_MAX_DRIVERS) return false;
    g_drivers[g_driver_count++] = drv;
    return true;
}

static bool sql_ieq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char) *a) != tolower((unsigned char) *b)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

const Sql_Driver *sql_driver_by_name(const char *name) {
    sql_drivers_seed_builtins();
    if (!name || !name[0]) return NULL;
    if (sql_ieq(name, "SQLITE3")) name = "sqlite";
    if (sql_ieq(name, "POSTGRESQL")) name = "postgres";
    for (size_t i = 0; i < g_driver_count; ++i) {
        if (sql_ieq(g_drivers[i]->meta.name, name)) {
            return g_drivers[i];
        }
    }
    return NULL;
}

const Sql_Driver *sql_driver_for_dsn(const char *spec, const char **out_dsn) {
    sql_drivers_seed_builtins();
    if (!spec) {
        if (out_dsn) *out_dsn = "";
        return sql_driver_by_name("sqlite");
    }
    for (size_t i = 0; i < g_driver_count; ++i) {
        const char *pfx = g_drivers[i]->meta.dsn_prefix;
        if (!pfx || !pfx[0]) continue;
        size_t plen = strlen(pfx);
        if (strncmp(spec, pfx, plen) == 0) {
            if (out_dsn) *out_dsn = spec + plen;
            return g_drivers[i];
        }
    }
    if (out_dsn) *out_dsn = spec;
    return sql_driver_by_name("sqlite");
}

const Sql_Driver *sql_driver_for(sql_lang_t lang) {
    switch (lang) {
    case SQL_SQLITE:   return sql_driver_by_name("sqlite");
    case SQL_MYSQL:    return sql_driver_by_name("mysql");
    case SQL_POSTGRES: return sql_driver_by_name("postgres");
    case SQL_LANG_COUNT: break;
    }
    return NULL;
}

db_t *db_open_driver(const Sql_Driver *drv, const char *dsn) {
    if (!drv || !dsn || !dsn[0]) return NULL;
    db_t *db = calloc(1, sizeof(*db));
    if (!db) return NULL;
    db->lang      = drv->meta.legacy_lang;
    db->drv       = drv;
    db->access    = DB_ACCESS_RW;
    db->store_id  = -1;
    db->pool_slot = -1;
    db->dsn       = strdup(dsn);
    if (!db->dsn) {
        free(db);
        return NULL;
    }
    if (!db->drv->open(db, dsn)) {
        nob_log(NOB_ERROR, "db_open: %s: %s", dsn, db->drv->errmsg(db));
        free(db->dsn);
        free(db);
        return NULL;
    }
    return db;
}

static bool sql_tok_ieq(const char *s, size_t len, const char *lit) {
    size_t n = strlen(lit);
    if (len != n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (toupper((unsigned char) s[i]) != lit[i]) return false;
    }
    return true;
}

static bool sql_ro_forbidden_kw(const char *tok, size_t len) {
    static const char *const bad[] = {
        "INSERT", "UPDATE", "DELETE", "REPLACE", "MERGE", "CREATE",
        "DROP", "ALTER", "TRUNCATE", "ATTACH", "DETACH", "VACUUM",
        "REINDEX", "PRAGMA", "GRANT", "REVOKE", "BEGIN", "COMMIT",
        "ROLLBACK", "SAVEPOINT", "INTO",
    };
    for (size_t i = 0; i < ARRAY_LEN(bad); ++i) {
        if (sql_tok_ieq(tok, len, bad[i])) return true;
    }
    return false;
}

/* Strict single-statement SELECT/WITH check for DB_ACCESS_RO handles. */
bool sql_query_is_read_only(const char *query) {
    if (!query) return false;
    bool saw_first = false;
    bool saw_semi  = false;
    bool in_sq     = false;
    bool in_dq     = false;
    for (size_t i = 0; query[i] != '\0'; ) {
        char c = query[i];
        if (in_sq) {
            if (c == '\'' && query[i + 1] == '\'') { i += 2; continue; }
            if (c == '\'') in_sq = false;
            ++i;
            continue;
        }
        if (in_dq) {
            if (c == '"' && query[i + 1] == '"') { i += 2; continue; }
            if (c == '"') in_dq = false;
            ++i;
            continue;
        }
        if (isspace((unsigned char) c)) { ++i; continue; }
        if (c == '-' && query[i + 1] == '-') {
            i += 2;
           while (query[i] != '\0' && query[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && query[i + 1] == '*') {
            i += 2;
            while (query[i] != '\0') {
                if (query[i] == '*' && query[i + 1] == '/') { i += 2; break; }
                ++i;
            }
            continue;
        }
        if (saw_semi) return false; // reject stacked statements
        if (c == ';') { saw_semi = true; ++i; continue; }
        if (c == '\'') { in_sq = true; ++i; continue; }
        if (c == '"')  { in_dq = true; ++i; continue; }
        if (isalpha((unsigned char) c) || c == '_') {
            size_t start = i;
            while (isalnum((unsigned char) query[i]) || query[i] == '_') ++i;
            size_t len = i - start;
            if (!saw_first) {
                if (!sql_tok_ieq(query + start, len, "SELECT") &&
                    !sql_tok_ieq(query + start, len, "WITH")) {
                    return false;
                }
                saw_first = true;
            } else if (sql_ro_forbidden_kw(query + start, len)) {
                return false;
            }
            continue;
        }
        if (!saw_first) return false;
        ++i;
    }
    return saw_first;
}

db_t *db_open(sql_lang_t lang, const char *dsn) {
    const Sql_Driver *drv = sql_driver_for(lang);
    if (!drv) {
        nob_log(NOB_ERROR, "db_open: SQL dialect %d is not built in", (int) lang);
        return NULL;
    }
    return db_open_driver(drv, dsn);
}

static bool sql_match_tok(const char *p, const char *tok, size_t *tok_len) {
    size_t n = strlen(tok);
    if (strncmp(p, tok, n) != 0) return false;
    char next = p[n];
    if (isalnum((unsigned char) next) || next == '_') return false;
    *tok_len = n;
    return true;
}

// Rewrites unquoted '?' placeholders to <ph_prefix><1..N> when needed.
// Returns heap string (caller frees) or NULL if query needs no rewrite.
char *sql_rewrite_query(const Sql_Driver *drv, const char *query) {
    if (!drv || !query) return NULL;
    bool need_ph = drv->meta.ph_prefix
                && strcmp(drv->meta.ph_prefix, "?") != 0
                && strchr(query, '?') != NULL;
    bool need_at = strchr(query, '@') != NULL;
    if (!need_ph && !need_at) return NULL;
    bool is_mysql = drv->meta.name && strcmp(drv->meta.name, "mysql") == 0;

    String_Builder sb = {0};
    int idx           = 0;
    bool expanded     = false;
    bool in_sq        = false;
    bool in_dq        = false;
    for (size_t i = 0; query[i] != '\0'; ) {
        char c = query[i];
        if (in_sq) {
            sb_append_buf(&sb, &c, 1);
            if (is_mysql && c == '\\' && query[i + 1] != '\0') {
                sb_append_buf(&sb, &query[i + 1], 1);
                i += 2;
                continue;
            }
            if (c == '\'') {
                if (query[i + 1] == '\'') {
                    sb_append_buf(&sb, &query[i + 1], 1);
                    i += 2;
                    continue;
                }
                in_sq = false;
            }
            ++i;
            continue;
        }
        if (in_dq) {
            sb_append_buf(&sb, &c, 1);
            if (c == '"') {
                if (query[i + 1] == '"') {
                    sb_append_buf(&sb, &query[i + 1], 1);
                    i += 2;
                    continue;
                }
                in_dq = false;
            }
            ++i;
            continue;
        }
        if (c == '-' && query[i + 1] == '-') {
            while (query[i] != '\0' && query[i] != '\n') {
                sb_append_buf(&sb, &query[i], 1);
                ++i;
            }
            continue;
        }
        if (c == '/' && query[i + 1] == '*') {
            sb_append_buf(&sb, "/*", 2);
            i += 2;
            while (query[i] != '\0') {
                sb_append_buf(&sb, &query[i], 1);
                if (query[i] == '*' && query[i + 1] == '/') {
                    sb_append_buf(&sb, "/", 1);
                    i += 2;
                    break;
                }
                ++i;
            }
            continue;
        }
        if (c == '\'') { in_sq = true; sb_append_buf(&sb, &c, 1); ++i; continue; }
        if (c == '"')  { in_dq = true; sb_append_buf(&sb, &c, 1); ++i; continue; }
        if (c == '?' && need_ph) {
            ++idx;
            sb_appendf(&sb, "%s%d", drv->meta.ph_prefix, idx);
            ++i;
            continue;
        }
        if (c == '@' && need_at) {
            size_t tlen = 0;
            const char *rep = NULL;
            if (sql_match_tok(query + i, "@NOW_UTC", &tlen)) {
                rep = drv->meta.now_utc;
            } else if (sql_match_tok(query + i, "@NOW_PLUS_7D", &tlen)) {
                rep = drv->meta.now_plus_7d;
            } else if (sql_match_tok(query + i, "@DIV", &tlen)) {
                rep = drv->meta.int_div;
            } else if (sql_match_tok(query + i, "@IS_NULL_EQ", &tlen)) {
                rep = drv->meta.is_null_eq;
            } else if (sql_match_tok(query + i, "@INSERT_IGNORE", &tlen)) {
                rep = drv->meta.insert_ignore;
            } else if (sql_match_tok(query + i, "@ON_CONFLICT_IGNORE", &tlen)) {
                rep = drv->meta.on_conflict_ignore;
            }
            if (rep != NULL) {
                sb_append_cstr(&sb, rep);
                expanded = true;
                i += tlen;
                continue;
            }
        }
        sb_append_buf(&sb, &c, 1);
        ++i;
    }
    if (!expanded && idx == 0) {
        sb_free(sb);
        return NULL;
    }
    sb_append_null(&sb);
    return sb.items;
}

// ---- Optional structured CRUD (driver hook OR default SQL builder) ------

static bool db_ident_ok(const char *s) {
    if (!s || !s[0]) return false;
    for (const char *p = s; *p; ++p) {
        char c = *p;
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
               || (c >= '0' && c <= '9') || c == '_' || c == '.';
        if (!ok) return false;
    }
    return true;
}

static bool db_append_filters_sql(String_Builder *sb, const Db_Find_Opt *spec,
                                  sql_val *binds, size_t *nbinds, size_t max_binds)
{
    if (!spec || spec->filter_count == 0) return true;
    sb_append_cstr(sb, " WHERE ");
    for (size_t i = 0; i < spec->filter_count; ++i) {
        const Db_Filter *f = &spec->filters[i];
        if (!f->op || !db_ident_ok(f->col)) return false;
        if (i > 0) sb_append_cstr(sb, " AND ");
        if (strcmp(f->op, "IS_NULL") == 0) {
            sb_appendf(sb, "%s IS NULL", f->col);
        } else if (strcmp(f->op, "NOT_NULL") == 0) {
            sb_appendf(sb, "%s IS NOT NULL", f->col);
        } else {
            const char *op = NULL;
            if (strcmp(f->op, "=") == 0  || strcmp(f->op, "!=") == 0
            ||  strcmp(f->op, ">") == 0  || strcmp(f->op, "<") == 0
            ||  strcmp(f->op, ">=") == 0 || strcmp(f->op, "<=") == 0
            ||  strcmp(f->op, "LIKE") == 0) {
                op = f->op;
            }
            if (!op) return false;
            if (*nbinds >= max_binds) return false;
            sb_appendf(sb, "%s %s ?", f->col, op);
            binds[(*nbinds)++] = f->val;
        }
    }
    return true;
}

bool db_crud_insert(db_t *db, const char *table, const Db_KV *fields, size_t count) {
    if (!db || !db->drv || !table || !fields || count == 0) return false;
    if (db->drv->crud_insert) return db->drv->crud_insert(db, table, fields, count);
    if (!db->drv->meta.is_sql || !db_ident_ok(table)) return false;

    String_Builder sb = {0};
    sql_val *args = malloc(count * sizeof(*args));
    if (!args) return false;

    sb_appendf(&sb, "INSERT INTO %s (", table);
    for (size_t i = 0; i < count; ++i) {
        if (!db_ident_ok(fields[i].col)) { free(args); sb_free(sb); return false; }
        if (i > 0) sb_append_cstr(&sb, ", ");
        sb_append_cstr(&sb, fields[i].col);
        args[i] = fields[i].val;
    }
    sb_append_cstr(&sb, ") VALUES (");
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) sb_append_cstr(&sb, ", ");
        sb_append_cstr(&sb, "?");
    }
    sb_append_cstr(&sb, ");");
    sb_append_null(&sb);

    bool ok = sql_exec_v(db, sb.items, args, count);
    free(args);
    sb_free(sb);
    return ok;
}

bool db_crud_update(db_t *db, const char *table, const char *id_col, String_View id,
                    const Db_KV *fields, size_t count)
{
    if (!db || !db->drv || !table || !id_col || !fields || count == 0) return false;
    if (db->drv->crud_update) return db->drv->crud_update(db, table, id_col, id, fields, count);
    if (!db->drv->meta.is_sql || !db_ident_ok(table) || !db_ident_ok(id_col)) return false;

    String_Builder sb = {0};
    sql_val *args = malloc((count + 1) * sizeof(*args));
    if (!args) return false;

    sb_appendf(&sb, "UPDATE %s SET ", table);
    for (size_t i = 0; i < count; ++i) {
        if (!db_ident_ok(fields[i].col)) { free(args); sb_free(sb); return false; }
        if (i > 0) sb_append_cstr(&sb, ", ");
        sb_appendf(&sb, "%s = ?", fields[i].col);
        args[i] = fields[i].val;
    }
    sb_appendf(&sb, " WHERE %s = ?;", id_col);
    sb_append_null(&sb);
    args[count] = SQL_SV(id);

    bool ok = sql_exec_v(db, sb.items, args, count + 1);
    free(args);
    sb_free(sb);
    return ok;
}

bool db_crud_delete(db_t *db, const char *table, const char *id_col, String_View id) {
    if (!db || !db->drv || !table || !id_col) return false;
    if (db->drv->crud_delete) return db->drv->crud_delete(db, table, id_col, id);
    if (!db->drv->meta.is_sql || !db_ident_ok(table) || !db_ident_ok(id_col)) return false;
    String_Builder sb = {0};
    sb_appendf(&sb, "DELETE FROM %s WHERE %s = ?;", table, id_col);
    sb_append_null(&sb);
    bool ok = sql_exec(db, sb.items, SQL_SV(id));
    sb_free(sb);
    return ok;
}

bool db_crud_count(db_t *db, const Db_Find_Opt *spec, size_t *out) {
    if (!db || !db->drv || !spec || !spec->table || !out) return false;
    if (db->drv->crud_count) return db->drv->crud_count(db, spec, out);
    if (!db->drv->meta.is_sql || !db_ident_ok(spec->table)) return false;

    String_Builder sb = {0};
    sb_appendf(&sb, "SELECT COUNT(*) FROM %s", spec->table);
    sql_val binds[32];
    size_t nbinds = 0;
    if (!db_append_filters_sql(&sb, spec, binds, &nbinds, 32)) {
        sb_free(sb);
        return false;
    }
    sb_append_cstr(&sb, ";");
    sb_append_null(&sb);

    sql_stmt st = {0};
    bool ok = false;
    if (sql_prepare_bind_v(db, sb.items, &st, binds, nbinds)) {
        if (sql_step(&st) == SQL_ROW) {
            long long v = sql_col_int64(&st, 0);
            if (v < 0) v = 0;
            *out = (size_t) v;
            ok = true;
        }
        sql_finalize(&st);
    }
    sb_free(sb);
    return ok;
}

bool db_crud_find(db_t *db, const Db_Find_Opt *spec,
                  const char *const *select_cols, size_t select_count,
                  Db_Rows *out)
{
    if (!db || !db->drv || !spec || !spec->table || !select_cols
        || select_count == 0 || !out) {
        return false;
    }
    if (db->drv->crud_find) {
        return db->drv->crud_find(db, spec, select_cols, select_count, out);
    }
    if (!db->drv->meta.is_sql || !db_ident_ok(spec->table)) return false;

    String_Builder sb = {0};
    sb_append_cstr(&sb, "SELECT ");
    for (size_t i = 0; i < select_count; ++i) {
        if (!db_ident_ok(select_cols[i])) { sb_free(sb); return false; }
        if (i > 0) sb_append_cstr(&sb, ", ");
        sb_append_cstr(&sb, select_cols[i]);
    }
    sb_appendf(&sb, " FROM %s", spec->table);

    sql_val binds[32];
    size_t nbinds = 0;
    if (!db_append_filters_sql(&sb, spec, binds, &nbinds, 32)) {
        sb_free(sb);
        return false;
    }
    if (spec->order_by) {
        if (!db_ident_ok(spec->order_by)) {
            sb_free(sb);
            return false;
        }
        const char *dir = "ASC";
        if (spec->order_desc) dir = "DESC";
        sb_appendf(&sb, " ORDER BY %s %s", spec->order_by, dir);
    } else if (spec->limit > 0 && db->drv->meta.limit_style == SQL_OFFSET_FETCH) {
        sb_append_cstr(&sb, " ORDER BY (SELECT NULL)");
    }
    if (spec->limit > 0) {
        if (db->drv->meta.limit_style == SQL_OFFSET_FETCH) {
            sb_appendf(&sb, " OFFSET %zu ROWS FETCH NEXT %zu ROWS ONLY",
                       spec->offset, spec->limit);
        } else {
            sb_appendf(&sb, " LIMIT %zu OFFSET %zu", spec->limit, spec->offset);
        }
    }
    sb_append_cstr(&sb, ";");
    sb_append_null(&sb);

    sql_stmt st = {0};
    bool ok = false;
    if (sql_prepare_bind_v(db, sb.items, &st, binds, nbinds)) {
        Sql_Step rc;
        while ((rc = sql_step(&st)) == SQL_ROW) {
            Db_Row_Vals row = {0};
            row.count = select_count;
            row.values = calloc(select_count, sizeof(char *));
            if (!row.values) { rc = SQL_ERROR; break; }
            for (size_t c = 0; c < select_count; ++c) {
                const char *v = sql_col_text(&st, (int) c);
                if (v) {
                    row.values[c] = strdup(v);
                    if (!row.values[c]) {
                        for (size_t k = 0; k < c; ++k) free(row.values[k]);
                        free(row.values);
                        row.values = NULL;
                        rc = SQL_ERROR;
                        break;
                    }
                }
            }
            if (!row.values) break;
            da_append(out, row);
        }
        ok = (rc == SQL_DONE);
        sql_finalize(&st);
    }
    sb_free(sb);
    return ok;
}

void db_rows_free(Db_Rows *rows) {
    if (!rows) return;
    for (size_t i = 0; i < rows->count; ++i) {
        for (size_t c = 0; c < rows->items[i].count; ++c) {
            free(rows->items[i].values[c]);
        }
        free(rows->items[i].values);
    }
    free(rows->items);
    memset(rows, 0, sizeof(*rows));
}
bool sql_exec_fields(db_t *db, const char *query, const Sql_Fields *f,
                     const String_View *vals, size_t nvals)
{
    if (!db || !query || !f || !vals || nvals < f->count) return false;
    sql_stmt stmt = {0};
    if (!sql_prepare(db, query, &stmt)) return false;
    bool ok = true;
    for (size_t i = 0; i < f->count; ++i) {
        if (!sql_bind_next(&stmt, sql_field_val(&f->items[i], vals[i]))) {
            ok = false;
            break;
        }
    }
    if (ok && !sql_final_step(&stmt)) {
        ok = false;
    }
    sql_finalize(&stmt);
    return ok;
}

bool sql_prepare_bind_v(db_t *db, const char *query, sql_stmt *out,
                        const sql_val *args, size_t nargs)
{
    if (!sql_prepare(db, query, out)) return false;
    for (size_t i = 0; i < nargs; ++i) {
        if (!sql_bind_next(out, args[i])) {
            sql_finalize(out);
            return false;
        }
    }
    return true;
}
// db_close() lives in db.c: closing must first hand a pooled connection back
// to the pool (see db_pool_release) instead of destroying it.

const char *db_errmsg(db_t *db) {
    if (!db || !db->drv || !db->drv->errmsg) return "no database connection";
    return db->drv->errmsg(db);
}

bool db_msg_is_unique(const char *msg) {
    if (!msg) return false;
    return strstr(msg, "UNIQUE constraint failed") != NULL ||  // sqlite
           strstr(msg, "Duplicate entry") != NULL ||           // mysql
           strstr(msg, "duplicate key value") != NULL;         // postgres
}

bool db_mkdir_recursive(const char *path) {
    if (!path || !path[0]) return false;

    // Walk the path, creating each prefix (mkdir(2) only makes one level and
    // does not fail on an existing directory, which is exactly what we want).
    // Windows accepts both separators, so "\" walks the same way "/" does,
    // and a drive prefix ("C:") is not a directory of its own.
    char *buf = temp_sprintf("%s", path);
    char *p = buf + 1;
    if (strlen(buf) > 3 && buf[1] == ':') p = buf + 3;
    for (; *p; ++p) {
        if (*p != '/' && *p != '\\') continue;
        char sep = *p;
        *p = '\0';
        if (we_mkdir(buf, 0755) != 0 && errno != EEXIST) {
            nob_log(NOB_ERROR, "could not create directory `%s`: %s", buf,
                    strerror(errno));
            return false;
        }
        *p = sep;
    }
    if (we_mkdir(buf, 0755) != 0 && errno != EEXIST) {
        nob_log(NOB_ERROR, "could not create directory `%s`: %s", buf,
                strerror(errno));
        return false;
    }
    return true;
}
