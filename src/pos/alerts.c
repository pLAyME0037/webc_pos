#include "alerts.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"
enum {
    ALRT_ALERT_TYPE, ALRT_RAW_PAYLOAD, ALRT_USER_ID, ALRT_ORDER_ID,
    ALRT_IS_SEEN, ALRT_IS_SENT, ALRT_COUNT
};

static const Sql_Fields alrt_fields = SQL_FIELDS_INIT(

    [ALRT_ALERT_TYPE] = { "alert_type", SQLF_TEXT },
    [ALRT_RAW_PAYLOAD] = { "raw_payload", SQLF_TEXT },
    [ALRT_USER_ID] = { "user_id", FLD_OPT|SQLF_NULL_EMPTY },
    [ALRT_ORDER_ID] = { "order_id", FLD_OPT|SQLF_NULL_EMPTY },
    [ALRT_IS_SEEN] = { "is_seen", FLD_OPT|SQLF_INT0 },
    [ALRT_IS_SENT] = { "is_sent", FLD_OPT|SQLF_INT0 },

);



// =========================================================================
// /pos/alerts: user/order FKs (both nullable) + alert_type + raw_payload
// + a {is_seen,is_sent} flags stack cell (0/1 MD_CHOICE per flag - the
// flags store integer CHECK (0,1) columns, so free-text inputs would
// let a hand-rolled POST poison the column; Phase 13 contract test).
// created_at rides its column default (not a form key).
// =========================================================================

MD_Columns md_alerts_columns = MD_COLS_INIT(
    // user FK label is users.name (0003 GENERATED TRIM(first..last)):
    // rows show the person, not the login. Flags stack stays at td[3]
    // (user, order, type, FLAGS, payload) - the contract test pins it.
    MD_FK("user_id", "User", "users", "name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_FK("order_id", "Order", "orders", "order_number", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_FIELD("alert_type", "Type", COL_TYPE_TEXT),
    MD_STACK("Status",
        MD_CHOICE("is_seen", "Seen", ((const char*[]){"0", "1", NULL}), COL_TYPE_TEXT),
        MD_CHOICE("is_sent", "Sent", ((const char*[]){"0", "1", NULL}), COL_TYPE_TEXT)
    ),
    MD_FIELD("raw_payload", "Payload", COL_TYPE_TEXTAREA),
);
// DB mutations only -- list loading lives in the master_child engine.
static bool create_alert(db_t *db, String_View *values, size_t count) {
    if (count < alrt_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO system_alerts (user_id, order_id, "
                         "alert_type, raw_payload, is_seen, is_sent) "
                         "VALUES (?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO system_alerts (user_id, order_id, "
                         "alert_type, raw_payload, is_seen, is_sent) "
                         "VALUES (?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO system_alerts (user_id, order_id, "
                         "alert_type, raw_payload, is_seen, is_sent) "
                         "VALUES ($1, $2, $3, $4, $5, $6);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&alrt_fields.items[ALRT_USER_ID], values[2]),
        sql_field_val(&alrt_fields.items[ALRT_ORDER_ID], values[3]),
        sql_field_val(&alrt_fields.items[ALRT_ALERT_TYPE], values[0]),
        sql_field_val(&alrt_fields.items[ALRT_RAW_PAYLOAD], values[1]),
        sql_field_val(&alrt_fields.items[ALRT_IS_SEEN], values[4]),
        sql_field_val(&alrt_fields.items[ALRT_IS_SENT], values[5]));
}

static bool update_alert(db_t *db, String_View *values, size_t count,
                         String_View id)
{
    if (count < alrt_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE system_alerts SET "
                         "alert_type = COALESCE(NULLIF(?, ''), alert_type), "
                         "raw_payload = COALESCE(NULLIF(?, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id), "
                         "order_id = COALESCE(NULLIF(?, ''), order_id), "
                         "is_seen = COALESCE(?, is_seen), "
                         "is_sent = COALESCE(?, is_sent) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE system_alerts SET "
                         "alert_type = COALESCE(NULLIF(?, ''), alert_type), "
                         "raw_payload = COALESCE(NULLIF(?, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id), "
                         "order_id = COALESCE(NULLIF(?, ''), order_id), "
                         "is_seen = COALESCE(?, is_seen), "
                         "is_sent = COALESCE(?, is_sent) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE system_alerts SET "
                         "alert_type = COALESCE(NULLIF($1, ''), alert_type), "
                         "raw_payload = COALESCE(NULLIF($2, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF($3, ''), user_id), "
                         "order_id = COALESCE(NULLIF($4, ''), order_id), "
                         "is_seen = COALESCE($5, is_seen), "
                         "is_sent = COALESCE($6, is_sent) "
                         "WHERE id = $7;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        sql_null_if_empty(values[2]),
        sql_null_if_empty(values[3]),
        sql_null_or_int(values[ALRT_IS_SEEN]),
        sql_null_or_int(values[ALRT_IS_SENT]),
        SQL_SV(id));
}

static bool soft_delete_alert(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE system_alerts "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE system_alerts SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE system_alerts SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_alert(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE system_alerts SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE system_alerts SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE system_alerts SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_alerts(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "system_alerts",
        .title          = "Alerts",
        .id_column      = "id",
        .crud_path      = "/pos/alerts",
        .cols        = md_alerts_columns,
        .soft_delete    = 1,
        // Deep link from the dashboard queue: alerts nobody has seen
        .flag_params    = (const char *const[]){ "unread", NULL },
        .flag_where     = (const char *const[]){ "is_seen = 0", NULL },
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_alerts, alert, alrt_fields)
SERVE_UPDATE(pos_alerts, alert, alrt_fields)
SERVE_SOFT_DELETE(pos_alerts, alert)
