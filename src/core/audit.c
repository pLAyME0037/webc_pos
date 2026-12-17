#include "audit.h"

#include <stdio.h>
#include <string.h>

/* OS gate + socket shims: getpeername()/inet_ntop() come from Winsock2 on
 * Windows and from <sys/socket.h>/<arpa/inet.h> on POSIX. */
#include "src/platform/platform.h"

#include "src/auth/auth.h"
#include "src/http/utils.h"

#define AUDIT_VALUE_MAX 400

typedef struct {
    const char *plural;
    const char *table;
} Audit_Table;

// Keep in sync with the SERVE_* invocation sites (route plural is not always
// the table name: pos_users -> users, pos_dict -> dictionaries, ...).
static const Audit_Table audit_tables[] = {
    { "notes",                    "notes" },
    { "users",                    "users" },
    { "pos_config",               "system_configs" },
    { "pos_product_images",       "product_images" },
    { "pos_user_roles",           "user_roles" },
    { "pos_role_members",         "user_roles" },
    { "pos_org",                  "org_units" },
    { "pos_provinces",            "provinces" },
    { "pos_districts",            "districts" },
    { "pos_communes",             "communes" },
    { "pos_payments",             "payments" },
    { "pos_translations",         "translations" },
    { "pos_customer_interactions", "customer_interactions" },
    { "pos_roles",                "roles" },
    { "pos_permissions",          "permissions" },
    { "pos_role_permissions",     "role_permissions" },
    { "pos_ledger",               "journal_entries" },
    { "pos_deliveries",           "deliveries" },
    { "pos_shifts",               "pos_shifts" },
    { "pos_customers",            "customers" },
    { "pos_i18n",                 "languages" },
    { "pos_categories",           "categories" },
    { "pos_users",                "users" },
    { "pos_dict",                 "dictionaries" },
    { "pos_products",             "products" },
    { "pos_staff",                "staff" },
    { "pos_stocks",               "inventory_stocks" },
    { "pos_variants",             "product_variants" },
    { "pos_order_items",          "order_items" },
    { "pos_alerts",               "system_alerts" },
    { "pos_orders",               "orders" },
};

const char *audit_table_for_plural(const char *plural) {
    if (!plural) return "";
    for (size_t i = 0; i < ARRAY_LEN(audit_tables); ++i) {
        if (strcmp(audit_tables[i].plural, plural) == 0) {
            return audit_tables[i].table;
        }
    }
    return plural;  // fallback: most route plurals are already table names
}

static bool audit_redact_column(const char *name) {
    if (!name) return false;
    return strstr(name, "password") != NULL
        || strstr(name, "passwd") != NULL
        || strstr(name, "secret") != NULL
        || strstr(name, "token") != NULL
        || strstr(name, "hash") != NULL
        || strstr(name, "session") != NULL;
}

static void sb_append_json_value(String_Builder *sb, const char *v) {
    if (!v) {
        sb_append_cstr(sb, "null");
        return;
    }
    size_t len = strlen(v);
    if (len > AUDIT_VALUE_MAX) len = AUDIT_VALUE_MAX;
    sb_append_json_escaped(sb, temp_sprintf("%.*s", (int) len, v));
}

char *audit_snapshot(db_t *db, const char *table, const char *id) {
    if (!db || !table || !table[0] || !id || !id[0]) return NULL;
    char *q = temp_sprintf("SELECT * FROM %s WHERE id = ?;", table);
    sql_stmt stmt = {0};
    if (!sql_prepare(db, q, &stmt)
        || !sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(id)))
        || sql_step(&stmt) != SQL_ROW) {
        sql_finalize(&stmt);
        return NULL;
    }

    String_Builder sb = {0};
    sb_append_cstr(&sb, "{");
    int n = sql_col_count(&stmt);
    bool first = true;
    for (int i = 0; i < n; ++i) {
        const char *name = sql_column_name(&stmt, i);
        if (!name || !name[0]) continue;
        if (!first) sb_append_cstr(&sb, ",");
        first = false;
        sb_append_json_escaped(&sb, name);
        sb_append_cstr(&sb, ":");
        if (audit_redact_column(name)) {
            sb_append_cstr(&sb, "\"[redacted]\"");
        } else {
            sb_append_json_value(&sb, sql_col_text(&stmt, i));
        }
    }
    sb_append_cstr(&sb, "}");
    sql_finalize(&stmt);

    char *out = temp_sprintf("%.*s", (int) sb.count, sb.items ? sb.items : "");
    sb_free(sb);
    return out;
}

char *audit_last_insert_id(db_t *db, const char *table) {
    if (!db || !table || !table[0]) return NULL;
    const char *q = NULL;
    if (db->lang == SQL_SQLITE) {
        q = temp_sprintf("SELECT id FROM %s "
                         "WHERE rowid = last_insert_rowid();", table);
    } else if (db->lang == SQL_MYSQL) {
        // No auto-increment PK (TEXT uuid defaults), so MySQL cannot expose
        // the new id through LAST_INSERT_ID(); the newest row is the best
        // portable approximation inside the same transaction.
        q = temp_sprintf("SELECT id FROM %s "
                         "ORDER BY created_at DESC, id DESC LIMIT 1;", table);
    } else {
        return NULL;
    }
    sql_stmt stmt = {0};
    char *out = NULL;
    if (sql_prepare(db, q, &stmt) && sql_step(&stmt) == SQL_ROW) {
        const char *id = sql_col_text(&stmt, 0);
        if (id) out = temp_sprintf("%s", id);
    }
    sql_finalize(&stmt);
    return out;
}

const char *audit_source_for_uri(String_View uri) {
    if (uri.count >= 5 && memcmp(uri.data, "/pos/", 5) == 0)     return "POS";
    if (uri.count == 4 && memcmp(uri.data, "/pos", 4) == 0)      return "POS";
    if (uri.count >= 8 && memcmp(uri.data, "/product", 8) == 0)  return "STORE";
    if (uri.count >= 5 && memcmp(uri.data, "/cart", 5) == 0)     return "STORE";
    if (uri.count >= 8 && memcmp(uri.data, "/checkout", 8) == 0) return "STORE";
    if (uri.count >= 6 && memcmp(uri.data, "/order", 6) == 0)    return "STORE";
    if (uri.count >= 6 && memcmp(uri.data, "/login", 6) == 0)    return "AUTH";
    if (uri.count >= 7 && memcmp(uri.data, "/logout", 7) == 0)   return "AUTH";
    if (uri.count >= 7 && memcmp(uri.data, "/signup", 7) == 0)   return "AUTH";
    if (uri.count >= 7 && memcmp(uri.data, "/switch", 7) == 0)   return "AUTH";
    return "APP";
}

const char *audit_client_ip(Serve_Context *sc) {
    if (!sc) return "";
    String_View xff = http_req_header(sc, "x-forwarded-for");
    if (xff.count > 0) {
        // First comma-separated hop = the client; the rest are proxies.
        String_View first = xff;
        for (size_t i = 0; i < xff.count; ++i) {
            if (xff.data[i] == ',') {
                first.count = i;
                break;
            }
        }
        while (first.count > 0
               && (first.data[0] == ' ' || first.data[0] == '\t')) {
            first.data += 1;
            first.count -= 1;
        }
        while (first.count > 0
               && (first.data[first.count - 1] == ' '
                   || first.data[first.count - 1] == '\t')) {
            first.count -= 1;
        }
        if (first.count > 0) {
            return temp_sprintf("%.*s", (int) first.count, first.data);
        }
    }

    struct sockaddr_storage addr;
    socklen_t len = sizeof(addr);
    if (getpeername(sc->client_fd, (struct sockaddr *) &addr, &len) == 0) {
        char host[INET6_ADDRSTRLEN] = {0};
        if (addr.ss_family == AF_INET) {
            struct sockaddr_in *v4 = (struct sockaddr_in *) &addr;
            if (inet_ntop(AF_INET, &v4->sin_addr, host, sizeof(host))) {
                return temp_sprintf("%s", host);
            }
        } else if (addr.ss_family == AF_INET6) {
            struct sockaddr_in6 *v6 = (struct sockaddr_in6 *) &addr;
            if (inet_ntop(AF_INET6, &v6->sin6_addr, host, sizeof(host))) {
                return temp_sprintf("%s", host);
            }
        }
    }
    return "";
}

const char *audit_severity_for(const char *table, const char *action) {
    bool critical_table = table
        && (strcmp(table, "users") == 0
            || strcmp(table, "roles") == 0
            || strcmp(table, "permissions") == 0
            || strcmp(table, "role_permissions") == 0
            || strcmp(table, "user_roles") == 0
            || strcmp(table, "staff") == 0
            || strcmp(table, "payments") == 0
            || strcmp(table, "orders") == 0
            || strcmp(table, "journal_entries") == 0
            || strcmp(table, "inventory_stocks") == 0
            || strcmp(table, "products") == 0
            || strcmp(table, "product_reviews") == 0);
    if (action && (strcmp(action, "DELETE") == 0
                   || strcmp(action, "SOFT_DELETE") == 0)) {
        return critical_table ? "CRITICAL" : "WARN";
    }
    if (action && strcmp(action, "RESTORE") == 0) return "WARN";
    if (critical_table && action && strcmp(action, "UPDATE") == 0) return "WARN";
    return "INFO";
}

bool audit_log(db_t *db, Serve_Context *sc, const char *table,
               const char *record_id, const char *action,
               const char *old_values, const char *new_values,
               const char *severity) {
    const Auth_User *au = auth_current_user();
    return audit_log_as(db, sc,
                        au && au->id ? au->id : "",
                        au && au->role ? au->role : "",
                        table, record_id, action, old_values, new_values,
                        severity);
}

bool audit_log_as(db_t *db, Serve_Context *sc,
                  const char *actor_id, const char *actor_role,
                  const char *table, const char *record_id,
                  const char *action, const char *old_values,
                  const char *new_values, const char *severity) {
    if (!db || !table || !action) return false;

    String_View req = sb_to_sv(sc->request);
    String_View body = sb_to_sv(sc->body);
    String_View reason_sv = form_text(req, body, "reason");
    const char *reason = reason_sv.count
        ? temp_sprintf("%.*s", (int) reason_sv.count, reason_sv.data) : "";

    const char *src = audit_source_for_uri(sc->uri);
    const char *sev = severity && severity[0]
        ? severity : audit_severity_for(table, action);

    sql_val actor = actor_id && actor_id[0]
        ? SQL_SV(sv_from_cstr(actor_id)) : SQL_NIL();
    sql_val oldv = old_values ? SQL_SV(sv_from_cstr(old_values)) : SQL_NIL();
    sql_val newv = new_values ? SQL_SV(sv_from_cstr(new_values)) : SQL_NIL();

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE] = "INSERT INTO audit_logs "
            "(user_id, actor_role, table_name, record_id, action, "
             " old_values, new_values, ip, user_agent, request_path, "
             " reason, severity, source) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL] = "INSERT INTO audit_logs "
            "(user_id, actor_role, table_name, record_id, action, "
             " old_values, new_values, ip, user_agent, request_path, "
             " reason, severity, source) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO audit_logs "
            "(user_id, actor_role, table_name, record_id, action, "
             " old_values, new_values, ip, user_agent, request_path, "
             " reason, severity, source) "
            "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12, $13);",
    };
    sql_stmt stmt = {0};
    bool ok = sql_prepare(db, q[db->lang], &stmt)
        && sql_bind(&stmt, 1, actor)
        && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(actor_role)))
        && sql_bind(&stmt, 3, SQL_SV(sv_from_cstr(table)))
        && sql_bind(&stmt, 4, record_id
                    ? SQL_SV(sv_from_cstr(record_id)) : SQL_NIL())
        && sql_bind(&stmt, 5, SQL_SV(sv_from_cstr(action)))
        && sql_bind(&stmt, 6, oldv)
        && sql_bind(&stmt, 7, newv)
        && sql_bind(&stmt, 8, SQL_SV(sv_from_cstr(audit_client_ip(sc))))
        && sql_bind(&stmt, 9, SQL_SV(http_req_header(sc, "user-agent")))
        && sql_bind(&stmt, 10, SQL_SV(sc->uri))
        && sql_bind(&stmt, 11, SQL_SV(sv_from_cstr(reason)))
        && sql_bind(&stmt, 12, SQL_SV(sv_from_cstr(sev)))
        && sql_bind(&stmt, 13, SQL_SV(sv_from_cstr(src)))
        && sql_final_step(&stmt);
    sql_finalize(&stmt);
    return ok;
}
