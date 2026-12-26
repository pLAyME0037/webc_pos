#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/core/sha256.h"
#include "src/db/db.h"
#include "src/db/schema.h"
#include "src/http/serve.h"

// =========================================================================
// Portable DDL token expander (delegates to db->drv->expand_token first)
// =========================================================================

static bool tok_eq(const char *s, size_t len, const char *lit) {
    size_t n = strlen(lit);
    return len == n && memcmp(s, lit, n) == 0;
}

static bool str_ieq_c(const char *a, const char *b) {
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

static const char *uuid_default_for(const Sql_Driver *drv) {
    if (strcmp(drv->meta.name, "sqlite") == 0) {
        return "(lower(hex(randomblob(4))) || '-' || lower(hex(randomblob(2))) || '-4' || "
               "substr(lower(hex(randomblob(2))),2) || '-' || "
               "substr('89ab',abs(random()) % 4 + 1, 1) || "
               "substr(lower(hex(randomblob(2))),2) || '-' || "
               "lower(hex(randomblob(6))))";
    }
    if (strcmp(drv->meta.name, "mysql") == 0) return "((UUID()))";
    if (strcmp(drv->meta.name, "postgres") == 0) return "(gen_random_uuid()::text)";
    return "''";
}

static bool expand_slice(const Sql_Driver *drv, const char *src, size_t len,
                         String_Builder *out);

static bool expand_token_with_arg(const Sql_Driver *drv,
                                  const char *name, size_t nlen,
                                  const char *arg, size_t alen,
                                  String_Builder *out)
{
    while (alen > 0 && (arg[0] == ' ' || arg[0] == '\t')) {
        ++arg;
        --alen;
    }
    while (alen > 0 && (arg[alen - 1] == ' ' || arg[alen - 1] == '\t')) {
        --alen;
    }

    if (drv && drv->expand_token) {
        char *tbuf = temp_sprintf("%.*s", (int) nlen, name);
        char *abuf = temp_sprintf("%.*s", (int) alen, arg);
        if (drv->expand_token(tbuf, abuf, out)) return true;
    }

    bool is_mysql = strcmp(drv->meta.name, "mysql") == 0;
    bool is_pg = strcmp(drv->meta.name, "postgres") == 0;

    if (tok_eq(name, nlen, "KEY")) {
        if (is_mysql) sb_appendf(out, "VARCHAR(%.*s)", (int) alen, arg);
        else sb_append_cstr(out, "TEXT");
        return true;
    }
    if (tok_eq(name, nlen, "REF")) {
        if (!is_mysql) {
            sb_append_cstr(out, "REFERENCES ");
            return expand_slice(drv, arg, alen, out);
        }
        return true;
    }
    if (tok_eq(name, nlen, "MYSQL_ONLY")) {
        if (is_mysql) return expand_slice(drv, arg, alen, out);
        return true;
    }
    if (tok_eq(name, nlen, "NO_MYSQL")) {
        if (!is_mysql) return expand_slice(drv, arg, alen, out);
        return true;
    }
    if (tok_eq(name, nlen, "TS_DAY")) {
        if (is_mysql) sb_appendf(out, "DATE_FORMAT(%.*s, '%%Y-%%m-%%d')", (int) alen, arg);
        else if (is_pg) sb_appendf(out, "TO_CHAR(%.*s, 'YYYY-MM-DD')", (int) alen, arg);
        else sb_appendf(out, "strftime('%%Y-%%m-%%d', %.*s)", (int) alen, arg);
        return true;
    }
    if (tok_eq(name, nlen, "TS_WEEK")) {
        if (is_mysql) {
            sb_appendf(out, "CONCAT(YEAR(%.*s), '-W', LPAD(WEEK(%.*s), 2, '0'))",
                       (int) alen, arg, (int) alen, arg);
        } else if (is_pg) {
            sb_appendf(out, "TO_CHAR(%.*s, 'IYYY-\"W\"IW')", (int) alen, arg);
        } else {
            sb_appendf(out, "strftime('%%Y-W%%W', %.*s)", (int) alen, arg);
        }
        return true;
    }
    if (tok_eq(name, nlen, "TS_MONTH")) {
        if (is_mysql) sb_appendf(out, "DATE_FORMAT(%.*s, '%%Y-%%m')", (int) alen, arg);
        else if (is_pg) sb_appendf(out, "TO_CHAR(%.*s, 'YYYY-MM')", (int) alen, arg);
        else sb_appendf(out, "strftime('%%Y-%%m', %.*s)", (int) alen, arg);
        return true;
    }
    if (tok_eq(name, nlen, "TS_YEAR")) {
        if (is_mysql) sb_appendf(out, "YEAR(%.*s)", (int) alen, arg);
        else if (is_pg) sb_appendf(out, "TO_CHAR(%.*s, 'YYYY')", (int) alen, arg);
        else sb_appendf(out, "strftime('%%Y', %.*s)", (int) alen, arg);
        return true;
    }
    if (tok_eq(name, nlen, "DAYS_OVERDUE")) {
        if (is_mysql) sb_appendf(out, "CAST(DATEDIFF(CURDATE(), %.*s) AS SIGNED)", (int)alen, arg);
        else if (is_pg) sb_appendf(out, "(CURRENT_DATE - (%.*s)::date)", (int)alen, arg);
        else sb_appendf(out, "CAST(julianday('now') - julianday(%.*s) AS INTEGER)", (int)alen, arg);
        return true;
    }
    if (tok_eq(name, nlen, "TODAY_LTE")) {
        if (is_mysql) sb_appendf(out, "CURDATE() <= %.*s", (int) alen, arg);
        else if (is_pg) sb_appendf(out, "CURRENT_DATE <= (%.*s)::date", (int)alen, arg);
        else sb_appendf(out, "julianday('now') <= julianday(%.*s)", (int) alen, arg);
        return true;
    }
    if (tok_eq(name, nlen, "OVERDUE_LE")) {
        const char *comma = memchr(arg, ',', alen);
        if (!comma) return false;
        size_t l1 = (size_t) (comma - arg);
        const char *a2 = comma + 1;
        size_t l2 = alen - l1 - 1;
        while (l1 > 0 && (arg[l1 - 1] == ' ' || arg[l1 - 1] == '\t')) --l1;
        while (l2 > 0 && (a2[0] == ' ' || a2[0] == '\t')) { ++a2; --l2; }
        if (is_mysql) {
            sb_appendf(out, "DATEDIFF(CURDATE(), %.*s) <= %.*s", (int) l1, arg, (int) l2, a2);
        } else if (is_pg) {
            sb_appendf(out, "(CURRENT_DATE - (%.*s)::date) <= %.*s", (int) l1, arg, (int) l2, a2);
        } else {
            sb_appendf(out, "julianday('now') - julianday(%.*s) <= %.*s", (int) l1, arg, (int) l2, a2);
        }
        return true;
    }
    if (tok_eq(name, nlen, "IFNULL")) {
        // @IFNULL(a, b) -> IFNULL(...) everywhere except postgres,
        // which has no IFNULL() and wants COALESCE(...).
        if (is_pg) sb_appendf(out, "COALESCE(%.*s)", (int) alen, arg);
        else sb_appendf(out, "IFNULL(%.*s)", (int) alen, arg);
        return true;
    }
    nob_log(NOB_ERROR, "schema_expand: unknown token @%.*s(...)", (int) nlen, name);
    return false;
}

static bool expand_bare_token(const Sql_Driver *drv,
                              const char *name, size_t nlen,
                              String_Builder *out)
{
    if (drv && drv->expand_token) {
        char *tbuf = temp_sprintf("%.*s", (int) nlen, name);
        if (drv->expand_token(tbuf, NULL, out)) return true;
    }

    bool is_mysql = strcmp(drv->meta.name, "mysql") == 0;
    bool is_pg = strcmp(drv->meta.name, "postgres") == 0;

    if (tok_eq(name, nlen, "ID")) {
        if (is_mysql) sb_append_cstr(out, "VARCHAR(36)");
        else sb_append_cstr(out, "TEXT");
        return true;
    }
    if (tok_eq(name, nlen, "UUID_DEFAULT")) {
        sb_append_cstr(out, uuid_default_for(drv));
        return true;
    }
    if (tok_eq(name, nlen, "INT")) {
        if (is_mysql) sb_append_cstr(out, "INT");
        else sb_append_cstr(out, "INTEGER");
        return true;
    }
    if (tok_eq(name, nlen, "BIGINT")) {
        if (is_mysql || is_pg) sb_append_cstr(out, "BIGINT");
        else sb_append_cstr(out, "INTEGER");
        return true;
    }
    if (tok_eq(name, nlen, "REAL")) {
        if (is_mysql) sb_append_cstr(out, "DOUBLE");
        else if (is_pg) sb_append_cstr(out, "DOUBLE PRECISION");
        else sb_append_cstr(out, "REAL");
        return true;
    }
    if (tok_eq(name, nlen, "BLOB")) {
        if (is_pg) sb_append_cstr(out, "BYTEA");
        else sb_append_cstr(out, "BLOB");
        return true;
    }
    if (tok_eq(name, nlen, "TS_TYPE")) {
        if (is_mysql) sb_append_cstr(out, "DATETIME");
        else if (is_pg) sb_append_cstr(out, "TIMESTAMP");
        else sb_append_cstr(out, "TEXT");
        return true;
    }
    if (tok_eq(name, nlen, "TS_DEFAULT")) {
        if (is_mysql) sb_append_cstr(out, "DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP");
        else if (is_pg) sb_append_cstr(out, "TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP");
        else sb_append_cstr(out, "TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))");
        return true;
    }
    if (tok_eq(name, nlen, "TS_NULL")) {
        if (is_mysql) sb_append_cstr(out, "DATETIME NULL");
        else if (is_pg) sb_append_cstr(out, "TIMESTAMP NULL");
        else sb_append_cstr(out, "TEXT DEFAULT NULL");
        return true;
    }
    if (tok_eq(name, nlen, "FULLNAME_GEN")) {
        if (is_mysql) {
            sb_append_cstr(out,
                "VARCHAR(255) GENERATED ALWAYS AS (TRIM(CONCAT(last_name, ' ', first_name))) STORED");
        } else if (is_pg) {
            sb_append_cstr(out,
                "TEXT GENERATED ALWAYS AS (TRIM(last_name || ' ' || first_name)) STORED");
        } else {
            sb_append_cstr(out,
                "TEXT GENERATED ALWAYS AS (TRIM(first_name || ' ' || last_name)) VIRTUAL");
        }
        return true;
    }
    if (tok_eq(name, nlen, "LONGTEXT")) {
        if (is_mysql) sb_append_cstr(out, "MEDIUMTEXT");
        else sb_append_cstr(out, "TEXT");
        return true;
    }
    if (tok_eq(name, nlen, "IF_NOT_EXISTS")) {
        if (!is_mysql) sb_append_cstr(out, "IF NOT EXISTS");
        return true;
    }
    if (tok_eq(name, nlen, "IFNULL")) {
        if (is_pg) sb_append_cstr(out, "COALESCE");
        else sb_append_cstr(out, "IFNULL");
        return true;
    }
    nob_log(NOB_ERROR, "schema_expand: unknown token @%.*s", (int) nlen, name);
    return false;
}

static bool expand_slice(const Sql_Driver *drv, const char *src, size_t len,
                         String_Builder *out)
{
    size_t i = 0;
    while (i < len) {
        if (src[i] != '@') {
            sb_append_buf(out, src + i, 1);
            ++i;
            continue;
        }
        size_t start = i + 1;
        size_t j = start;
        while (j < len && (isalnum((unsigned char) src[j]) || src[j] == '_')) {
            ++j;
        }
        if (j == start) {
            sb_append_buf(out, src + i, 1);
            ++i;
            continue;
        }
        size_t nlen = j - start;
        if (j < len && src[j] == '(') {
            int depth = 1;
            bool in_sq = false;
            size_t k = j + 1;
            while (k < len && depth > 0) {
                char c = src[k];
                if (in_sq) {
                    if (c == '\'') {
                        if (k + 1 < len && src[k + 1] == '\'') {
                            k += 2;
                            continue;
                        }
                        in_sq = false;
                    }
                } else {
                    if (c == '\'') in_sq = true;
                    else if (c == '(') ++depth;
                    else if (c == ')') --depth;
                }
                ++k;
            }
            if (depth != 0) {
                nob_log(NOB_ERROR, "schema_expand: unclosed @%.*s(", (int) nlen, src + start);
                return false;
            }
            size_t alen = (k - 1) - (j + 1);
            if (!expand_token_with_arg(drv, src + start, nlen, src + j + 1, alen, out)) {
                return false;
            }
            i = k;
        } else {
            if (!expand_bare_token(drv, src + start, nlen, out)) {
                return false;
            }
            i = j;
        }
    }
    return true;
}

bool schema_expand_buf(const Sql_Driver *drv, const char *src, size_t len,
                       String_Builder *out)
{
    out->count = 0;
    if (!expand_slice(drv, src, len, out)) return false;
    sb_append_null(out);
    return true;
}

// =========================================================================
// Bundled migration discovery: flat files + per-unit directories + dialect overrides
// =========================================================================

typedef struct {
    char *unit;
    char *dialect; // "" = portable
    bool  is_sql;
    const unsigned char *data;
    size_t size;
} Mig_Candidate;

typedef struct {
    char *unit;
    bool  is_sql;
    const unsigned char *data;
    size_t size;
} Mig_Resolved;

static const char *normalize_dialect_tag(const char *tag) {
    if (!tag || !tag[0]) return "";
    if (str_ieq_c(tag, "sqlite3") || str_ieq_c(tag, "sqlite")) return "sqlite";
    if (str_ieq_c(tag, "postgresql") || str_ieq_c(tag, "postgres")) return "postgres";
    if (str_ieq_c(tag, "portable") || str_ieq_c(tag, "schema")) return "";
    return tag;
}

static bool parse_mig_path(const char *path,
                           const unsigned char *data,
                           size_t sz,
                           const char *mig_prefix,
                           Mig_Candidate *out)
{
    const char *rel = path;
    if (strncmp(rel, "./migrations/", 13) == 0) rel += 13;
    else if (strncmp(rel, "migrations/", 11) == 0) rel += 11;

    if (mig_prefix && mig_prefix[0]) {
        size_t plen = strlen(mig_prefix);
        if (strncmp(rel, mig_prefix, plen) != 0) return false;
        rel += plen;
    } else {
        const char *slash = strchr(rel, '/');
        if (slash && !(rel[0] >= '0' && rel[0] <= '9')) return false;
    }

    bool is_sql = false;
    size_t rlen = strlen(rel);
    if (rlen > 4 && strcmp(rel + rlen - 4, ".sql") == 0) {
        is_sql = true;
        rlen -= 4;
    } else if (rlen > 5 && strcmp(rel + rlen - 5, ".json") == 0) {
        is_sql = false;
        rlen -= 5;
    } else {
        return false;
    }

    char *stem = temp_sprintf("%.*s", (int) rlen, rel);
    char *slash = strrchr(stem, '/');
    if (slash) {
        *slash = '\0';
        const char *tag = normalize_dialect_tag(slash + 1);
        out->unit = strdup(stem);
        out->dialect = strdup(tag);
    } else {
        char *dot = strrchr(stem, '.');
        if (dot) {
            *dot = '\0';
            out->unit = strdup(stem);
            out->dialect = strdup(normalize_dialect_tag(dot + 1));
        } else {
            out->unit = strdup(stem);
            out->dialect = strdup("");
        }
    }
    out->is_sql = is_sql;
    out->data = data;
    out->size = sz;
    return true;
}

static size_t resolve_migrations(const Sql_Driver *drv,
                                 const char *mig_prefix,
                                 Mig_Resolved **out_list)
{
    size_t n = bundle_migration_count();
    Mig_Candidate *cands = calloc(n ? n : 1, sizeof(*cands));
    size_t nc = 0;
    for (size_t i = 0; i < n; ++i) {
        const char *path = NULL;
        const unsigned char *data = NULL;
        size_t sz = 0;
        if (!bundle_migration_at(i, &path, &data, &sz)) continue;
        if (parse_mig_path(path, data, sz, mig_prefix, &cands[nc])) ++nc;
    }

    Mig_Resolved *res = calloc(nc ? nc : 1, sizeof(*res));
    size_t nr = 0;
    for (size_t i = 0; i < nc; ++i) {
        bool seen = false;
        for (size_t j = 0; j < nr; ++j) {
            if (strcmp(res[j].unit, cands[i].unit) == 0) {
                seen = true;
                break;
            }
        }
        if (seen) continue;

        const Mig_Candidate *exact = NULL;
        const Mig_Candidate *portable = NULL;
        for (size_t k = 0; k < nc; ++k) {
            if (strcmp(cands[k].unit, cands[i].unit) != 0) continue;
            if (str_ieq_c(cands[k].dialect, drv->meta.name)) exact = &cands[k];
            else if (cands[k].dialect[0] == '\0') portable = &cands[k];
        }
        const Mig_Candidate *pick = exact;
        if (!pick && drv->meta.is_sql) pick = portable;
        if (pick) {
            res[nr].unit = strdup(pick->unit);
            res[nr].is_sql = pick->is_sql;
            res[nr].data = pick->data;
            res[nr].size = pick->size;
            ++nr;
        }
    }

    for (size_t i = 0; i < nc; ++i) {
        free(cands[i].unit);
        free(cands[i].dialect);
    }
    free(cands);
    *out_list = res;
    return nr;
}

static void free_resolved_migrations(Mig_Resolved *list, size_t n) {
    for (size_t i = 0; i < n; ++i) free(list[i].unit);
    free(list);
}

// =========================================================================
// Migrations(name, sha256, applied_at) + legacy in-place upgrade
// =========================================================================

typedef struct {
    bool has_table;
    bool has_query;
    bool has_name;
    bool has_sha256;
} Mig_Cols;

static bool migrations_inspect_default(db_t *db, Mig_Cols *out) {
    memset(out, 0, sizeof(*out));
    if (db->drv->migrations_inspect) {
        return db->drv->migrations_inspect(db, &out->has_table, &out->has_query,
                                           &out->has_name, &out->has_sha256);
    }
    const char *q = NULL;
    int name_col = 0;
    if (strcmp(db->drv->meta.name, "sqlite") == 0) {
        q = "PRAGMA table_info(Migrations);";
        name_col = 1;
    } else if (strcmp(db->drv->meta.name, "mysql") == 0) {
        q = "SELECT column_name FROM information_schema.columns "
            "WHERE table_schema = DATABASE() AND LOWER(table_name) = 'migrations';";
        name_col = 0;
    } else {
        q = "SELECT column_name FROM information_schema.columns "
            "WHERE table_schema = current_schema() AND LOWER(table_name) = 'migrations';";
        name_col = 0;
    }

    sql_stmt st = {0};
    if (!sql_prepare(db, q, &st)) return false;
    Sql_Step rc;
    while ((rc = sql_step(&st)) == SQL_ROW) {
        out->has_table = true;
        const char *col = sql_col_text(&st, name_col);
        if (str_ieq_c(col, "query"))  out->has_query = true;
        if (str_ieq_c(col, "name"))   out->has_name = true;
        if (str_ieq_c(col, "sha256")) out->has_sha256 = true;
    }
    sql_finalize(&st);
    return rc == SQL_DONE;
}

static bool create_migrations_table(db_t *db) {
    static const char ddl_tpl[] =
        "CREATE TABLE IF NOT EXISTS Migrations ("
        "name @KEY(191) PRIMARY KEY, "
        "sha256 @KEY(64) NOT NULL, "
        "applied_at @TS_DEFAULT"
        ");";
    String_Builder sb = {0};
    bool ok = schema_expand_buf(db->drv, ddl_tpl, strlen(ddl_tpl), &sb)
           && db->drv->exec_script(db, sb.items);
    sb_free(sb);
    return ok;
}

static const char *legacy_name_for_query(const char *q, size_t idx) {
    if (strstr(q, "0019_import_provenance") || strstr(q, "import_batches")) return "0019_import_provenance";
    if (strstr(q, "0018_report_i18n") || strstr(q, "report.ap_aging.title")) return "0018_report_i18n";
    if (strstr(q, "0017_role_perm_cleanup") || strstr(q, "ROLE_MANAGER")) return "0017_role_perm_cleanup";
    if (strstr(q, "0016_finance_core") || strstr(q, "chart_of_accounts")) return "0016_finance_core";
    if (strstr(q, "0015_activity_blame") || strstr(q, "actor_role")) return "0015_activity_blame";
    if (strstr(q, "0014_review_scale") || strstr(q, "product_review_stars")) return "0014_review_scale";
    if (strstr(q, "0013_nav_i18n") || strstr(q, "nav.Dashboard")) return "0013_nav_i18n";
    if (strstr(q, "0012_product_content") || strstr(q, "product_images")) return "0012_product_content";
    if (strstr(q, "0011_seed_config") || strstr(q, "pos.shop_name")) return "0011_seed_config";
    if (strstr(q, "0010_account_switch") || strstr(q, "switch_group")) return "0010_account_switch";
    if (strstr(q, "0009_geo_admin") || strstr(q, "Banteay Meanchey")) return "0009_geo_admin";
    if (strstr(q, "0008_role_workspace") || strstr(q, "SD.FINANCE")) return "0008_role_workspace";
    if (strstr(q, "0007_users_contact") || strstr(q, "UPDATE users SET phone = username")) return "0007_users_contact";
    if (strstr(q, "0006_i18n") || strstr(q, "auth.acct_add")) return "0006_i18n";
    if (strstr(q, "0005_auth") || strstr(q, "user_sessions")) return "0005_auth";
    if (strstr(q, "0004_seed_pos") || strstr(q, "sd-ou-phm")) return "0004_seed_pos";
    if (strstr(q, "0003_pos_eshop") || strstr(q, "system_configs")) return "0003_pos_eshop";
    if (strstr(q, "CREATE TABLE IF NOT EXISTS Users") || strstr(q, "CREATE TABLE IF NOT EXISTS users")) return "0002_users";
    if (strstr(q, "CREATE TABLE IF NOT EXISTS Notes") || strstr(q, "CREATE TABLE IF NOT EXISTS notes")) return "0001_notes";
    return temp_sprintf("legacy_%04zu", idx + 1);
}

static bool record_migration(db_t *db, const char *name, const char *sha,
                             const char *applied_at)
{
    if (db->drv->migrations_record) {
        return db->drv->migrations_record(db, name, sha, applied_at);
    }
    if (applied_at && applied_at[0]) {
        const char *q = "INSERT INTO Migrations (name, sha256, applied_at) VALUES (?, ?, ?) "
                        "ON CONFLICT (name) DO NOTHING;";
        if (strcmp(db->drv->meta.name, "sqlite") == 0) {
            q = "INSERT OR IGNORE INTO Migrations (name, sha256, applied_at) VALUES (?, ?, ?);";
        } else if (strcmp(db->drv->meta.name, "mysql") == 0) {
            q = "INSERT IGNORE INTO Migrations (name, sha256, applied_at) VALUES (?, ?, ?);";
        }
        return sql_exec(db, q,
                        SQL_SV(sv_from_cstr(name)),
                        SQL_SV(sv_from_cstr(sha)),
                        SQL_SV(sv_from_cstr(applied_at)));
    }
    const char *q = "INSERT INTO Migrations (name, sha256) VALUES (?, ?) "
                    "ON CONFLICT (name) DO UPDATE SET sha256 = EXCLUDED.sha256;";
    if (strcmp(db->drv->meta.name, "sqlite") == 0) {
        q = "INSERT OR REPLACE INTO Migrations (name, sha256) VALUES (?, ?);";
    } else if (strcmp(db->drv->meta.name, "mysql") == 0) {
        q = "REPLACE INTO Migrations (name, sha256) VALUES (?, ?);";
    }
    return sql_exec(db, q, SQL_SV(sv_from_cstr(name)), SQL_SV(sv_from_cstr(sha)));
}

static bool lookup_migration_sha(db_t *db, const char *name,
                                 char *out, size_t out_sz, bool *found)
{
    *found = false;
    out[0] = '\0';
    if (db->drv->migrations_lookup) {
        return db->drv->migrations_lookup(db, name, out, out_sz, found);
    }
    sql_stmt st = {0};
    if (!sql_prepare_bind(db, "SELECT sha256 FROM Migrations WHERE name = ? LIMIT 1;",
                          &st, SQL_SV(sv_from_cstr(name)))) {
        return false;
    }
    Sql_Step rc = sql_step(&st);
    if (rc == SQL_ROW) {
        const char *v = sql_col_text(&st, 0);
        if (v) snprintf(out, out_sz, "%s", v);
        *found = true;
    }
    sql_finalize(&st);
    return rc == SQL_ROW || rc == SQL_DONE;
}

static bool prepare_unit_payload(const Sql_Driver *drv, const Mig_Resolved *u,
                                 String_Builder *expanded, char sha[65])
{
    expanded->count = 0;
    if (u->is_sql && drv->meta.is_sql) {
        if (!schema_expand_buf(drv, (const char *) u->data, u->size, expanded)) {
            return false;
        }
        size_t len = expanded->count > 0 ? expanded->count - 1 : 0;
        sha256_hex(expanded->items, len, sha);
    } else {
        sb_append_buf(expanded, u->data, u->size);
        sb_append_null(expanded);
        sha256_hex(u->data, u->size, sha);
    }
    return true;
}

static bool apply_unit(db_t *db, const Mig_Resolved *u, const String_Builder *payload) {
    if (db->drv->apply_migration) {
        size_t len = payload->count > 0 ? payload->count - 1 : 0;
        return db->drv->apply_migration(db, u->unit, payload->items, len);
    }
    return sql_exec_script(db, payload->items);
}

typedef struct {
    char *name;
    char  sha[65];
    char *applied_at;
} Legacy_Mig;

static bool upgrade_legacy_migrations(db_t *db, const char *label,
                                      const Mig_Resolved *units, size_t nunits)
{
    Legacy_Mig *items = NULL;
    size_t count = 0, cap = 0;

    sql_stmt st = {0};
    if (!sql_prepare(db, "SELECT applied_at, query FROM Migrations;", &st)) {
        return false;
    }
    Sql_Step rc;
    while ((rc = sql_step(&st)) == SQL_ROW) {
        const char *at = sql_col_text(&st, 0);
        const char *q  = sql_col_text(&st, 1);
        if (count >= cap) {
            size_t next = cap ? cap * 2 : 32;
            Legacy_Mig *grown = realloc(items, next * sizeof(*items));
            if (!grown) {
                sql_finalize(&st);
                for (size_t i = 0; i < count; ++i) {
                    free(items[i].name);
                    free(items[i].applied_at);
                }
                free(items);
                return false;
            }
            items = grown;
            cap = next;
        }
        items[count].name = strdup(legacy_name_for_query(q ? q : "", count));
        items[count].applied_at = strdup(at ? at : "");
        sha256_hex(q ? q : "", q ? strlen(q) : 0, items[count].sha);
        ++count;
    }
    sql_finalize(&st);

    bool ok = (rc == SQL_DONE);
    if (ok) ok = sql_exec0(db, "DROP TABLE Migrations;");
    if (ok) ok = create_migrations_table(db);
    for (size_t i = 0; ok && i < count; ++i) {
        ok = record_migration(db, items[i].name, items[i].sha, items[i].applied_at);
    }
    if (ok) {
        nob_log(NOB_INFO, "%s: upgraded %zu legacy Migrations row(s) to (name, sha256)",
                label, count);
        if (count >= 19) {
            ok = sql_exec0(db, "DROP TABLE IF EXISTS financial_ledgers;");
        }
        String_Builder payload = {0};
        for (size_t i = 0; ok && i < nunits; ++i) {
            char sha[65];
            ok = prepare_unit_payload(db->drv, &units[i], &payload, sha);
            // Apply unconditionally: the units are CREATE ... IF NOT
            // EXISTS, so a fully-migrated legacy database only gains the
            // objects it never had (Phase 4's 0000_demo tables) while a
            // partial one is completed as before.
            if (ok) {
                ok = apply_unit(db, &units[i], &payload);
            }
            if (ok) {
                ok = record_migration(db, units[i].unit, sha, NULL);
            }
        }
        sb_free(payload);
    }

    for (size_t i = 0; i < count; ++i) {
        free(items[i].name);
        free(items[i].applied_at);
    }
    free(items);
    return ok;
}

Schema_Apply_Status schema_apply_and_upgrade_for(db_t *db, const char *label,
                                                 const char *mig_prefix,
                                                 bool allow_legacy_upgrade)
{
    Mig_Resolved *units = NULL;
    size_t nunits = resolve_migrations(db->drv, mig_prefix, &units);

    Mig_Cols cols = {0};
    if (!migrations_inspect_default(db, &cols)) {
        free_resolved_migrations(units, nunits);
        return SCHEMA_APPLY_ERROR;
    }

    if (!cols.has_table) {
        if (!create_migrations_table(db)) {
            free_resolved_migrations(units, nunits);
            return SCHEMA_APPLY_ERROR;
        }
    } else if (cols.has_query && (!cols.has_name || !cols.has_sha256)) {
        if (!allow_legacy_upgrade) {
            free_resolved_migrations(units, nunits);
            return SCHEMA_APPLY_ERROR;
        }
        bool ok = upgrade_legacy_migrations(db, label, units, nunits);
        free_resolved_migrations(units, nunits);
        if (ok) return SCHEMA_APPLY_OK;
        return SCHEMA_APPLY_ERROR;
    }

    String_Builder payload = {0};
    Schema_Apply_Status res = SCHEMA_APPLY_OK;
    for (size_t i = 0; i < nunits; ++i) {
        char want_sha[65];
        if (!prepare_unit_payload(db->drv, &units[i], &payload, want_sha)) {
            res = SCHEMA_APPLY_ERROR;
            break;
        }
        char got_sha[65] = {0};
        bool found = false;
        if (!lookup_migration_sha(db, units[i].unit, got_sha, sizeof(got_sha), &found)) {
            res = SCHEMA_APPLY_ERROR;
            break;
        }
        if (found) {
            if (strcmp(got_sha, want_sha) != 0) {
                fprintf(stderr, "ERROR: %s: migration `%s` sha256 mismatch "
                        "(expected %s, got %s)\n",
                        label, units[i].unit, want_sha, got_sha);
                res = SCHEMA_APPLY_MISMATCH;
                break;
            }
            continue;
        }
        nob_log(NOB_INFO, "%s: applying migration %s", label, units[i].unit);
        if (!apply_unit(db, &units[i], &payload)
            || !record_migration(db, units[i].unit, want_sha, NULL)) {
            res = SCHEMA_APPLY_ERROR;
            break;
        }
    }

    sb_free(payload);
    free_resolved_migrations(units, nunits);
    return res;
}

Schema_Apply_Status schema_apply_and_upgrade(db_t *db, const char *label) {
    return schema_apply_and_upgrade_for(db, label, NULL, true);
}
