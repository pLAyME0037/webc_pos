#include "orders.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/deliveries.h"
#include "src/http/utils.h"

static const Sql_Fields ord_fields = SQL_FIELDS_INIT(
    { "order_number",         SQLF_TEXT },
    { "org_unit_id",          SQLF_TEXT },
    { "staff_id",             SQLF_TEXT },
    { "customer_id",          SQLF_NULL_EMPTY },
    { "order_status_dict_id", SQLF_NULL_EMPTY },
    { "subtotal_minor",       SQLF_INT0 },
    { "discount_minor",       SQLF_INT0 },
    { "tax_minor",            SQLF_INT0 },
    { "total_amount_minor",   SQLF_INT0 },
    { "shift_id",             FLD_OPT|SQLF_NULL_EMPTY },
    { "delivery_fee_minor",   FLD_OPT|SQLF_INT0 },
    { "order_metadata",       FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// /pos/orders: order_number + org/staff/customer/status FKs + 4-part
// amounts cell. Children: order_items, payments, deliveries.
// shift_id/order_metadata/delivery_fee_minor are not form columns (populated
// by seeds or left on their defaults).
// =========================================================================

MD_Columns md_orders_columns = MD_COLS_INIT(
    MD_FIELD("order_number", "Order #", COL_TYPE_TEXT),
    MD_FK("org_unit_id", "Branch", "org_units", "ou_name", COL_TYPE_FK_SELECT),
    MD_FK("staff_id", "Cashier", "staff", "staff_code", COL_TYPE_FK_SELECT),
    MD_FK("customer_id", "Customer", "customers", "id", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_FK("order_status_dict_id", "Status", "dictionaries", "label", COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
          .fk_where = "category = 'ORDER_STATUS'"),
    MD_STACK("Amounts",
        MD_FIELD("subtotal_minor", "Subtotal", COL_TYPE_NUM),
        MD_FIELD("discount_minor", "Discount", COL_TYPE_NUM),
        MD_FIELD("tax_minor", "Tax", COL_TYPE_NUM),
        MD_FIELD("delivery_fee_minor", "Delivery Fee", COL_TYPE_NUM),
        MD_FIELD("total_amount_minor", "Total", COL_TYPE_NUM)
    ),
);

// DB mutations only -- list loading lives in the master_child engine.
// shift_id/order_metadata/delivery_fee_minor are not form columns (they come in
// as missing opts -> NULL/0) and are never UPDATEd. The form has no
// currency box: created orders take the schema defaults (KHR, fx 100),
// so base_total_khr = total_amount_minor (riels are already base).
static bool create_order(db_t *db, String_View *values, size_t count) {
    if (count < ord_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO orders "
                         "(order_number, org_unit_id, staff_id, customer_id, "
                          "order_status_dict_id, subtotal_minor, "
                          "discount_minor, tax_minor, delivery_fee_minor, "
                          "total_amount_minor, base_total_khr, shift_id, "
                          "order_metadata) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO orders "
                         "(order_number, org_unit_id, staff_id, customer_id, "
                          "order_status_dict_id, subtotal_minor, "
                          "discount_minor, tax_minor, delivery_fee_minor, "
                          "total_amount_minor, base_total_khr, shift_id, "
                          "order_metadata) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO orders "
                         "(order_number, org_unit_id, staff_id, customer_id, "
                          "order_status_dict_id, subtotal_minor, "
                          "discount_minor, tax_minor, delivery_fee_minor, "
                          "total_amount_minor, base_total_khr, shift_id, "
                          "order_metadata) "
                         "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, "
                                 "$11, $12, $13);",
    };
    return sql_exec(db, q[db->lang],
                    sql_field_val(&ord_fields.items[0], values[0]),
                    sql_field_val(&ord_fields.items[1], values[1]),
                    sql_field_val(&ord_fields.items[2], values[2]),
                    sql_field_val(&ord_fields.items[3], values[3]),
                    sql_field_val(&ord_fields.items[4], values[4]),
                    sql_field_val(&ord_fields.items[5], values[5]),
                    sql_field_val(&ord_fields.items[6], values[6]),
                    sql_field_val(&ord_fields.items[7], values[7]),
                    sql_field_val(&ord_fields.items[10], values[10]),
                    sql_field_val(&ord_fields.items[8], values[8]),
                    sql_field_val(&ord_fields.items[8], values[8]),
                    sql_field_val(&ord_fields.items[9], values[9]),
                    sql_field_val(&ord_fields.items[11], values[11]));
}

// shift_id/order_metadata/delivery_fee_minor are intentionally not UPDATEd:
// they are not form columns, so a bind could only ever keep them.
static bool update_order(db_t *db, String_View *values, size_t count,
                         String_View id)
{
    if (count < ord_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE orders SET "
                         "order_number = COALESCE(NULLIF(?, ''), order_number), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF(?, ''), staff_id), "
                         "customer_id = COALESCE(NULLIF(?, ''), customer_id), "
                         "order_status_dict_id = COALESCE(NULLIF(?, ''), "
                         "order_status_dict_id), "
                         "subtotal_minor = COALESCE(?, subtotal_minor), "
                         "discount_minor = COALESCE(?, discount_minor), "
                         "tax_minor = coalesce(?, tax_minor), "
                         "total_amount_minor = coalesce(?, total_amount_minor) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE orders SET "
                         "order_number = COALESCE(NULLIF(?, ''), order_number), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF(?, ''), staff_id), "
                         "customer_id = COALESCE(NULLIF(?, ''), customer_id), "
                         "order_status_dict_id = COALESCE(NULLIF(?, ''), "
                         "order_status_dict_id), "
                         "subtotal_minor = COALESCE(?, subtotal_minor), "
                         "discount_minor = COALESCE(?, discount_minor), "
                         "tax_minor = coalesce(?, tax_minor), "
                         "total_amount_minor = coalesce(?, total_amount_minor) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE orders SET "
                         "order_number = COALESCE(NULLIF($1, ''), order_number), "
                         "org_unit_id = COALESCE(NULLIF($2, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF($3, ''), staff_id), "
                         "customer_id = COALESCE(NULLIF($4, ''), customer_id), "
                         "order_status_dict_id = COALESCE(NULLIF($5, ''), "
                         "order_status_dict_id), "
                         "subtotal_minor = COALESCE($6, subtotal_minor), "
                         "discount_minor = COALESCE($7, discount_minor), "
                         "tax_minor = coalesce($8, tax_minor), "
                         "total_amount_minor = coalesce($9, total_amount_minor) "
                         "WHERE id = $10;",
    };
    if (!sql_exec(db, q[db->lang],
            SQL_SV(values[0]), SQL_SV(values[1]), SQL_SV(values[2]),
            SQL_SV(values[3]), SQL_SV(values[4]),
            sql_null_or_int(values[5]), sql_null_or_int(values[6]),
            sql_null_or_int(values[7]), sql_null_or_int(values[8]),
            SQL_SV(id))) {
        return false;
    }

    // A changed total keeps the KHR base in step (the form only writes
    // KHR orders: fx 100, riels are already base).
    if (values[8].count != 0) {
        static const char *const bq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = "UPDATE orders SET base_total_khr = "
                           "CASE WHEN currency_code = 'USD' "
                           "THEN (total_amount_minor * fx_rate_x100 + 5000) "
                                "/ 10000 ELSE total_amount_minor END "
                           "WHERE id = ?;",
            [SQL_MYSQL]  = "UPDATE orders SET base_total_khr = "
                           "CASE WHEN currency_code = 'USD' "
                           "THEN (total_amount_minor * fx_rate_x100 + 5000) "
                                "DIV 10000 ELSE total_amount_minor END "
                           "WHERE id = ?;",
            [SQL_POSTGRES] = "UPDATE orders SET base_total_khr = "
                           "CASE WHEN currency_code = 'USD' "
                           "THEN (total_amount_minor * fx_rate_x100 + 5000) "
                                "/ 10000 ELSE total_amount_minor END "
                           "WHERE id = $1;",
        };
        return sql_exec(db, bq[db->lang], SQL_SV(id));
    }
    return true;
}

static bool soft_delete_order(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE orders "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE orders SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE orders SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static bool restore_order(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE orders SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE orders SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE orders SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static MD_Columns md_pos_payment_columns = MD_COLS_INIT(
    { .name = "payment_method_dict_id", .label = "Method",
      .flags = COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
      .fk_table = "dictionaries", .fk_label = "label",
      .fk_where = "category = 'PAYMENT_METHOD'" },
    MD_STACK("Payment",
        MD_FIELD("applied_minor", "Amount", COL_TYPE_NUM),
        MD_FIELD("payment_status", "Status", COL_TYPE_TEXT)
    ),
    { .name = "transaction_ref", .label = "Ref", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
);
void serve_pos_orders(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "order_items",
            .title        = "Items",
            .fk_column    = "order_id",
            .id_column    = "id",
            .crud_path    = "/pos/order_items",
            .cols         =  MD_COLS(
                MD_FK("product_id", "Product", "products", "name", COL_TYPE_FK_SELECT),
                MD_FK("variant_id", "Variant", "product_variants", "variant_name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
                MD_STACK("Line",
                    MD_FIELD("unit_price_minor", "Unit", COL_TYPE_NUM),
                    MD_FIELD("qty_milli", "Qty", COL_TYPE_NUM),
                    MD_FIELD("total_line_minor", "Total", COL_TYPE_NUM)
                ),
            ),
            .soft_delete  = 1,
        }, {
            .table        = "payments",
            .title        = "Payments",
            .fk_column    = "order_id",
            .id_column    = "id",
            .crud_path    = "/pos/payments",
            .cols         = MD_COLS(
                MD_FK("payment_method_dict_id", "Method", "dictionaries", "label", COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
                      .fk_where = "category = 'PAYMENT_METHOD'"),
                MD_STACK("Payment",
                    MD_FIELD("applied_minor", "Amount", COL_TYPE_NUM),
                    MD_FIELD("payment_status", "Status", COL_TYPE_TEXT)),
                MD_FIELD("transaction_ref", "Ref", COL_TYPE_TEXT|MD_COL_NULLABLE)),
            // Payments are financial history (no deleted_at): no trash.
            .soft_delete  = 0,
            .no_delete    = 1,
        }, {
            .table        = "deliveries",
            .title        = "Delivery",
            .fk_column    = "order_id",
            .id_column    = "id",
            .crud_path    = "/pos/deliveries",
            .cols         = md_pos_delivery_columns,
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "orders",
        .title          = "Orders",
        .id_column      = "id",
        .crud_path      = "/pos/orders",
        .cols           = md_orders_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
        // Orders are never a directly-filled list: rows come from the
        // sale/checkout flow, so the search row is the practical view
        // and the add form stays hidden.
        .no_live        = 1,
        .no_create      = 1,
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_orders, order, ord_fields)
SERVE_UPDATE(pos_orders, order, ord_fields)
SERVE_SOFT_DELETE(pos_orders, order)
