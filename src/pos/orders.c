#include "orders.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/http/utils.h"

// =========================================================================
// /pos/orders: order_number + org/staff/customer/status FKs + 4-part
// amounts cell. Children: order_items, payments, deliveries.
// shift_id/order_metadata/delivery_fee_minor are not form columns (populated
// by seeds or left on their defaults).
// =========================================================================

MD_Column md_orders_columns[] = {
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
};
const size_t md_orders_columns_count = ARRAY_LEN(md_orders_columns);

// Child tab shapes (view-local).
static MD_Column md_pos_order_item_columns[] = {
    { .name = "product_id", .label = "Product", .flags = COL_TYPE_FK_SELECT,
 .fk_table = "products", .fk_label = "name" },
    { .name = "variant_id", .label = "Variant", .flags = COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
 .fk_table = "product_variants",
      .fk_label = "variant_name" },
    MD_STACK("Line",
        MD_FIELD("unit_price_minor", "Unit", COL_TYPE_NUM),
        MD_FIELD("qty_milli", "Qty", COL_TYPE_NUM),
        MD_FIELD("total_line_minor", "Total", COL_TYPE_NUM)
    ),
};
static const size_t md_pos_order_item_columns_count =
    ARRAY_LEN(md_pos_order_item_columns);

static MD_Column md_pos_payment_columns[] = {
    { .name = "payment_method_dict_id", .label = "Method",
      .flags = COL_TYPE_FK_SELECT | MD_COL_NULLABLE, 
      .fk_table = "dictionaries", .fk_label = "label",
      .fk_where = "category = 'PAYMENT_METHOD'" },
    MD_STACK("Payment",
        MD_FIELD("applied_minor", "Amount", COL_TYPE_NUM),
        MD_FIELD("payment_status", "Status", COL_TYPE_TEXT)
    ),
    { .name = "transaction_ref", .label = "Ref", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
};
static const size_t md_pos_payment_columns_count =
    ARRAY_LEN(md_pos_payment_columns);

static MD_Column md_pos_delivery_columns[] = {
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
};
static const size_t md_pos_delivery_columns_count =
    ARRAY_LEN(md_pos_delivery_columns);

// DB mutations only -- list loading lives in the master_child engine.
// shift_id/order_metadata/delivery_fee_minor are not form columns (they come in
// as missing opts -> NULL/0) and are never UPDATEd. The form has no
// currency box: created orders take the schema defaults (KHR, fx 100),
// so base_total_khr = total_amount_minor (riels are already base).
static bool create_order(db_t *db, String_View *fields, size_t count) {
    if (count < 12) return false;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))       return_defer(false);
    if (!sql_bind(&stmt, 1,  SQL_SV(fields[0])))    return_defer(false); // number
    if (!sql_bind(&stmt, 2,  SQL_SV(fields[1])))    return_defer(false); // org
    if (!sql_bind(&stmt, 3,  SQL_SV(fields[2])))    return_defer(false); // staff
    if (!sql_bind(&stmt, 4,  sql_fgsv(fields[3])))  return_defer(false); // customer
    if (!sql_bind(&stmt, 5,  sql_fgsv(fields[4])))  return_defer(false); // status
    if (!sql_bind(&stmt, 6,  sql_num(fields[5])))   return_defer(false); // subtotal
    if (!sql_bind(&stmt, 7,  sql_num(fields[6])))   return_defer(false); // discount
    if (!sql_bind(&stmt, 8,  sql_num(fields[7])))   return_defer(false); // tax
    if (!sql_bind(&stmt, 9,  sql_num(fields[10])))  return_defer(false); // delivery
    if (!sql_bind(&stmt, 10, sql_num(fields[8])))   return_defer(false); // total
    if (!sql_bind(&stmt, 11, sql_num(fields[8])))   return_defer(false); // base (KHR)
    if (!sql_bind(&stmt, 12, sql_fgsv(fields[9])))  return_defer(false); // shift
    if (!sql_bind(&stmt, 13, sql_fgsv(fields[11]))) return_defer(false); // metadata
    if (!sql_final_step(&stmt))                     return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

// shift_id/order_metadata/delivery_fee_minor are intentionally not UPDATEd:
// they are not form columns, so a bind could only ever keep them.
static bool update_order(db_t *db, String_View *fields, size_t count,
                         String_View id)
{
    if (count < 12) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE orders SET "
                         "order_number = COALESCE(NULLIF(?, ''), order_number), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF(?, ''), staff_id), "
                         "customer_id = COALESCE(NULLIF(?, ''), customer_id), "
                         "order_status_dict_id = COALESCE(NULLIF(?, ''), "
                         "order_status_dict_id), "
                         "subtotal_minor = COALESCE(NULLIF(?, ''), "
                         "subtotal_minor), "
                         "discount_minor = COALESCE(NULLIF(?, ''), "
                         "discount_minor), "
                         "tax_minor = COALESCE(NULLIF(?, ''), tax_minor), "
                         "total_amount_minor = COALESCE(NULLIF(?, ''), "
                         "total_amount_minor) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE orders SET "
                         "order_number = COALESCE(NULLIF(?, ''), order_number), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF(?, ''), staff_id), "
                         "customer_id = COALESCE(NULLIF(?, ''), customer_id), "
                         "order_status_dict_id = COALESCE(NULLIF(?, ''), "
                         "order_status_dict_id), "
                         "subtotal_minor = COALESCE(NULLIF(?, ''), "
                         "subtotal_minor), "
                         "discount_minor = COALESCE(NULLIF(?, ''), "
                         "discount_minor), "
                         "tax_minor = COALESCE(NULLIF(?, ''), tax_minor), "
                         "total_amount_minor = COALESCE(NULLIF(?, ''), "
                         "total_amount_minor) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE orders SET "
                         "order_number = COALESCE(NULLIF($1, ''), order_number), "
                         "org_unit_id = COALESCE(NULLIF($2, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF($3, ''), staff_id), "
                         "customer_id = COALESCE(NULLIF($4, ''), customer_id), "
                         "order_status_dict_id = COALESCE(NULLIF($5, ''), "
                         "order_status_dict_id), "
                         "subtotal_minor = COALESCE(NULLIF($6, ''), "
                         "subtotal_minor), "
                         "discount_minor = COALESCE(NULLIF($7, ''), "
                         "discount_minor), "
                         "tax_minor = COALESCE(NULLIF($8, ''), tax_minor), "
                         "total_amount_minor = COALESCE(NULLIF($9, ''), "
                         "total_amount_minor) "
                         "WHERE id = $10;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    for (int i = 1; i <= 9; ++i) {
        if (!sql_bind(&stmt, i, SQL_SV(fields[i - 1]))) return_defer(false);
    }
    if (!sql_bind(&stmt, 10, SQL_SV(id))) return_defer(false);
    if (!sql_final_step(&stmt))           return_defer(false);

    // A changed total keeps the KHR base in step (the form only writes
    // KHR orders: fx 100, riels are already base).
    if (fields[8].count) {
        sql_finalize(&stmt);
        stmt = (sql_stmt) {0};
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
        if (!sql_prepare(db, bq[db->lang], &stmt)) return_defer(false);
        if (!sql_bind(&stmt, 1, SQL_SV(id)))       return_defer(false);
        if (!sql_final_step(&stmt))                return_defer(false);
    }
defer:
    sql_finalize(&stmt);
    return result;
}

static bool soft_delete_order(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE orders "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE orders SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE orders SET deleted_at = now() WHERE id = $1;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(id)))      return_defer(false);
    if (!sql_final_step(&stmt))               return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

static bool restore_order(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE orders SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE orders SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE orders SET deleted_at = NULL WHERE id = $1;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(id)))      return_defer(false);
    if (!sql_final_step(&stmt))               return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

void serve_pos_orders(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "order_items",
            .title        = "Items",
            .fk_column    = "order_id",
            .id_column    = "id",
            .crud_path    = "/pos/order_items",
            .columns      = md_pos_order_item_columns,
            .column_count = md_pos_order_item_columns_count,
            .soft_delete  = 1,
        },
        {
            .table        = "payments",
            .title        = "Payments",
            .fk_column    = "order_id",
            .id_column    = "id",
            .crud_path    = "/pos/payments",
            .columns      = md_pos_payment_columns,
            .column_count = md_pos_payment_columns_count,
            // Payments are financial history (no deleted_at): no trash.
            .soft_delete  = 0,
            .no_delete    = 1,
        },
        {
            .table        = "deliveries",
            .title        = "Delivery",
            .fk_column    = "order_id",
            .id_column    = "id",
            .crud_path    = "/pos/deliveries",
            .columns      = md_pos_delivery_columns,
            .column_count = md_pos_delivery_columns_count,
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "orders",
        .title          = "Orders",
        .id_column      = "id",
        .crud_path      = "/pos/orders",
        .columns        = md_orders_columns,
        .column_count   = md_orders_columns_count,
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

static const char *ord_fields[] = {
    "order_number", "org_unit_id", "staff_id", "customer_id",
    "order_status_dict_id", "subtotal_minor", "discount_minor", "tax_minor",
    "total_amount_minor",
};
static const char *ord_opt_fields[] = {
    "shift_id", "delivery_fee_minor", "order_metadata",
};
SERVE_CREATE(pos_orders, order, ord_fields, ord_opt_fields)
SERVE_UPDATE(pos_orders, order, ord_fields, ord_opt_fields)
SERVE_SOFT_DELETE(pos_orders, order)
