#include "deliveries.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields dl_fields = SQL_FIELDS_INIT(
    { "recipient_name",    SQLF_TEXT },
    { "recipient_phone",   SQLF_TEXT },
    { "delivery_address",  SQLF_TEXT },
    { "delivery_status",   SQLF_TEXT },
    { "delivery_cost_khr", SQLF_INT0 },
    { "driver_staff_id",   SQLF_NULL_EMPTY },
    { "order_id",          FLD_OPT|SQLF_NULL_EMPTY },
    { "delivery_metadata", FLD_OPT|SQLF_NULL_EMPTY },
    { "dispatched_at",     FLD_OPT|SQLF_NULL_EMPTY },
    { "delivered_at",      FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// deliveries rows: created/edited from the /pos/orders Delivery child tab
// (order_id rides the form's query string; UNIQUE(order_id) = one
// delivery per order), and listed by the standalone /pos/deliveries page
// (wiki/finance.md 4.4: the dashboard queue's "pending deliveries" row
// deep-links to ?status=pending). dispatched_at/delivered_at/
// delivery_metadata are not form columns (left NULL until a driver
// workflow sets them).
// =========================================================================

// Shared by the orders child tab and the standalone master page (the
// alerts.h pattern: one column shape, two render sites).
MD_Columns md_pos_delivery_columns = MD_COLS_INIT(
    { .name = "driver_staff_id", .label = "Driver",
      .flags = COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
      .fk_table = "staff",
      .fk_label = "COALESCE((SELECT u.name FROM users u "
                       "WHERE u.id = staff.user_id), staff.id)" },
    MD_STACK("Recipient",
        MD_FIELD("recipient_name", "Name", COL_TYPE_TEXT),
        MD_FIELD("recipient_phone", "Phone", COL_TYPE_TEXT),
        MD_FIELD("delivery_address", "Address", COL_TYPE_TEXT)
    ),
    MD_STACK("Delivery",
        MD_FIELD("delivery_status", "Status", COL_TYPE_TEXT),
        MD_FIELD("delivery_cost_khr", "Cost", COL_TYPE_NUM)
    ),
);

// The standalone list page: read-only (writes stay on the orders child
// tab / its POST routes) with the status flag filter the dashboard
// queue's deep link uses.
void serve_pos_deliveries(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "deliveries",
        .title          = "Deliveries",
        .id_column      = "id",
        .crud_path      = "/pos/deliveries",
        .cols           = md_pos_delivery_columns,
        .soft_delete    = 1,
        .read_only      = 1,
        // Deep link from the dashboard queue: unassigned-pending runs
        .flag_params    = (const char *const[]) { "status", NULL },
        .flag_where     = (const char *const[]) {
            "delivery_status = '{v}'",
            NULL
        },
    };
    serve_master_child(sc, &config);
}

static bool create_delivery(db_t *db, String_View *values, size_t count) {
    if (count < dl_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO deliveries "
                         "(order_id, driver_staff_id, delivery_status, "
                          "recipient_name, recipient_phone, delivery_address, "
                          "delivery_cost_khr, dispatched_at, delivered_at, "
                          "delivery_metadata) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO deliveries "
                         "(order_id, driver_staff_id, delivery_status, "
                          "recipient_name, recipient_phone, delivery_address, "
                          "delivery_cost_khr, dispatched_at, delivered_at, "
                          "delivery_metadata) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO deliveries "
                         "(order_id, driver_staff_id, delivery_status, "
                          "recipient_name, recipient_phone, delivery_address, "
                          "delivery_cost_khr, dispatched_at, delivered_at, "
                          "delivery_metadata) "
                         "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10);",
    };
    String_View status = sv_from_cstr("pending");
    if (values[3].count != 0) status = values[3];
    return sql_exec(db, q[db->lang],
        sql_field_val(&dl_fields.items[6], values[6]),
        sql_field_val(&dl_fields.items[5], values[5]),
        SQL_SV(status),
        sql_field_val(&dl_fields.items[0], values[0]),
        sql_field_val(&dl_fields.items[1], values[1]),
        sql_field_val(&dl_fields.items[2], values[2]),
        sql_field_val(&dl_fields.items[4], values[4]),
        sql_field_val(&dl_fields.items[8], values[8]),
        sql_field_val(&dl_fields.items[9], values[9]),
        sql_field_val(&dl_fields.items[7], values[7]));
}

// dispatched_at/delivered_at/delivery_metadata are not form columns ->
// not UPDATEd.
static bool update_delivery(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < dl_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE deliveries SET "
                         "driver_staff_id = COALESCE(NULLIF(?, ''), driver_staff_id), "
                         "delivery_status = COALESCE(NULLIF(?, ''), delivery_status), "
                         "recipient_name = COALESCE(NULLIF(?, ''), recipient_name), "
                         "recipient_phone = COALESCE(NULLIF(?, ''), recipient_phone), "
                         "delivery_address = COALESCE(NULLIF(?, ''), delivery_address), "
                         "delivery_cost_khr = COALESCE(?, delivery_cost_khr) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE deliveries SET "
                         "driver_staff_id = COALESCE(NULLIF(?, ''), driver_staff_id), "
                         "delivery_status = COALESCE(NULLIF(?, ''), delivery_status), "
                         "recipient_name = COALESCE(NULLIF(?, ''), recipient_name), "
                         "recipient_phone = COALESCE(NULLIF(?, ''), recipient_phone), "
                         "delivery_address = COALESCE(NULLIF(?, ''), delivery_address), "
                         "delivery_cost_khr = COALESCE(?, delivery_cost_khr) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE deliveries SET "
                         "driver_staff_id = COALESCE(NULLIF($1, ''), driver_staff_id), "
                         "delivery_status = COALESCE(NULLIF($2, ''), delivery_status), "
                         "recipient_name = COALESCE(NULLIF($3, ''), recipient_name), "
                         "recipient_phone = COALESCE(NULLIF($4, ''), recipient_phone), "
                         "delivery_address = COALESCE(NULLIF($5, ''), delivery_address), "
                         "delivery_cost_khr = COALESCE($6, delivery_cost_khr) "
                         "WHERE id = $7;",
    };
    return sql_exec(db, q[db->lang],
        sql_null_if_empty(values[5]), SQL_SV(values[3]),
        SQL_SV(values[0]), SQL_SV(values[1]), SQL_SV(values[2]),
        sql_null_or_int(values[4]), SQL_SV(id));
}

static bool soft_delete_delivery(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE deliveries "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE deliveries SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE deliveries SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static bool restore_delivery(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE deliveries SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE deliveries SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE deliveries SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

SERVE_CREATE(pos_deliveries, delivery, dl_fields)
SERVE_UPDATE(pos_deliveries, delivery, dl_fields)
SERVE_SOFT_DELETE(pos_deliveries, delivery)
