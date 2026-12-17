#include <errno.h>
#include <stdlib.h>
#include <string.h>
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
db_t *db_open(sql_lang_t lang, const char *dsn) {
    if (!dsn || !dsn[0]) return NULL;

    db_t *db = calloc(1, sizeof(*db));
    if (!db) return NULL;
    db->lang = lang;
    db->pool_slot = -1;
    db->dsn = strdup(dsn);
    if (!db->dsn) {
        free(db);
        return NULL;
    }

    switch (lang) {
    case SQL_SQLITE:
        db->drv = &drv_sqlite;
        break;
    case SQL_MYSQL:
        db->drv = &drv_mysql;
        break;
    case SQL_POSTGRES:
        db->drv = &drv_postgres;
        break;
    case SQL_LANG_COUNT:
        snprintf(db->err, sizeof(db->err), "SQL dialect %d is not built in",
                 (int) lang);
        break;
    }

    if (!db->drv || !db->drv->open(db, dsn)) {
        nob_log(NOB_ERROR, "db_open: %s: %s", dsn,
                db->drv ? db->drv->errmsg(db) : db->err);
        free(db->dsn);
        free(db);
        return NULL;
    }
    return db;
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

const Sql_Driver *sql_driver_for(sql_lang_t lang) {
    switch (lang) {
    case SQL_SQLITE:
        return &drv_sqlite;
    case SQL_MYSQL:
        return &drv_mysql;
    case SQL_POSTGRES:
        return &drv_postgres;
    case SQL_LANG_COUNT:
        break;
    }
    return NULL;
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
