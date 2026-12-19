#include "activity.h"

#include <string.h>

#include "src/auth/auth.h"
#include "src/http/utils.h"

#define VISITOR_COOKIE "webc_vid"

const char *shop_visitor_id(Serve_Context *sc) {
    String_View raw = {0};
    if (http_cookie_find(sc, VISITOR_COOKIE, &raw) && raw.count > 0
        && raw.count < 40) {
        bool ok = true;
        for (size_t i = 0; i < raw.count; ++i) {
            char c = raw.data[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                  || (c >= '0' && c <= '9') || c == '-' || c == '_')) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return temp_sprintf("%.*s", (int) raw.count, raw.data);
        }
    }

    char id[37] = {0};
    if (!webc_uuid(id)) return "";
    http_set_cookie(sc, temp_sprintf(
        VISITOR_COOKIE "=%s; Path=/; HttpOnly; SameSite=Lax; Max-Age=31536000",
        id));
    return temp_strdup(id);
}

// The signed-in user's linked customers row (users.customer_id), if any.
static const char *activity_customer_id(db_t *db, const char *user_id) {
    if (!db || !user_id || !user_id[0]) return "";
    static const char q[] =
        "SELECT COALESCE(customer_id, '') FROM users WHERE id = ?;";
    char out[40] = {0};
    sql_stmt stmt = {0};
    if (sql_prepare(db, q, &stmt)
        && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(user_id)))
        && sql_step(&stmt) == SQL_ROW) {
        const char *v = sql_col_text(&stmt, 0);
        if (v) snprintf(out, sizeof(out), "%s", v);
    }
    sql_finalize(&stmt);
    return temp_strdup(out);
}

char *shop_activity_payload(const char *const *keys,
                            const char *const *values, size_t pairs) {
    String_Builder sb = {0};
    sb_append_cstr(&sb, "{");
    for (size_t i = 0; i < pairs; ++i) {
        if (i > 0) sb_append_cstr(&sb, ",");
        sb_append_json_escaped(&sb, keys[i] ? keys[i] : "");
        sb_append_cstr(&sb, ":");
        if (values[i]) {
            sb_append_json_escaped(&sb, values[i]);
        } else {
            sb_append_cstr(&sb, "null");
        }
    }
    sb_append_cstr(&sb, "}");
    char *out = temp_sprintf("%.*s", (int) sb.count,
                             sb.items ? sb.items : "{}");
    sb_free(sb);
    return out;
}

bool shop_activity_log(db_t *db, Serve_Context *sc, int kind,
                       const char *payload) {
    if (!db || !sc || !payload || !payload[0]) return false;

    const Auth_User *au = auth_current_user();
    const char *user_id = au && au->id ? au->id : "";
    const char *customer_id = activity_customer_id(db, user_id);
    const char *visitor_id = shop_visitor_id(sc);
    if (!visitor_id[0]) return false;

    char id[37] = {0};
    if (!webc_uuid(id)) return false;

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO customer_interactions "
                         "(id, user_id, customer_id, kind, raw_payload, "
                         " visitor_id, source) "
                         "VALUES (?, ?, ?, ?, ?, ?, 'STORE');",
        [SQL_MYSQL]    = "INSERT INTO customer_interactions "
                         "(id, user_id, customer_id, kind, raw_payload, "
                         " visitor_id, source) "
                         "VALUES (?, ?, ?, ?, ?, ?, 'STORE');",
        [SQL_POSTGRES] = "INSERT INTO customer_interactions "
                         "(id, user_id, customer_id, kind, raw_payload, "
                         " visitor_id, source) "
                         "VALUES ($1, $2, $3, $4, $5, $6, 'STORE');",
    };
    sql_stmt stmt = {0};
    bool ok = sql_prepare(db, q[db->lang], &stmt)
        && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(id)))
        && sql_bind(&stmt, 2, user_id[0]
                    ? SQL_SV(sv_from_cstr(user_id)) : SQL_NIL())
        && sql_bind(&stmt, 3, customer_id[0]
                    ? SQL_SV(sv_from_cstr(customer_id)) : SQL_NIL())
        && sql_bind(&stmt, 4, SQL_I(kind))
        && sql_bind(&stmt, 5, SQL_SV(sv_from_cstr(payload)))
        && sql_bind(&stmt, 6, SQL_SV(sv_from_cstr(visitor_id)))
        && sql_final_step(&stmt);
    sql_finalize(&stmt);

    if (ok) {
        // Edge row on every dialect: trg_customer_interactions_edge_insert
        // is gone (Phase 5 moved the invariant into C).
        static const char *const edge[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "INSERT OR IGNORE INTO customer_interaction_kinds "
                             "(interaction_id, kind) VALUES (?, ?);",
            [SQL_MYSQL]    = "INSERT IGNORE INTO customer_interaction_kinds "
                             "(interaction_id, kind) VALUES (?, ?);",
            [SQL_POSTGRES] = "INSERT INTO customer_interaction_kinds "
                             "(interaction_id, kind) VALUES ($1, $2) "
                             "ON CONFLICT DO NOTHING;",
        };
        sql_stmt es = {0};
        ok = sql_prepare(db, edge[db->lang], &es)
            && sql_bind(&es, 1, SQL_SV(sv_from_cstr(id)))
            && sql_bind(&es, 2, SQL_I(kind))
            && sql_final_step(&es);
        sql_finalize(&es);
    }
    return ok;
}
