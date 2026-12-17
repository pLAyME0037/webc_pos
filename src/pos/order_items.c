#include "order_items.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields oi_fields = SQL_FIELDS_INIT(
    { "product_id",       SQLF_TEXT },
    { "variant_id",       SQLF_NULL_EMPTY },
    { "unit_price_minor", SQLF_INT0 },
    { "qty_milli",        SQLF_INT0 },
    { "total_line_minor", SQLF_INT0 },
    { "cogs_khr",       FLD_OPT|SQLF_INT0 },
    { "discount_minor", FLD_OPT|SQLF_INT0 },
    { "tax_minor",      FLD_OPT|SQLF_INT0 },
    { "order_id",       FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// order_items rows: created/edited from the /pos/orders Items child tab
// (order_id rides the form's query string). cogs_khr / discount_minor /
// tax_minor are not form columns (business-computed; default 0 here).
// Money is integer minor units; qty_milli = qty x 1000 (1000 = 1.000).
// =========================================================================

static bool create_order_item(db_t *db, String_View *values, size_t count) {
    if (count < oi_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO order_items "
                         "(order_id, product_id, variant_id, "
                          "unit_price_minor, qty_milli, discount_minor, "
                          "tax_minor, total_line_minor, cogs_khr) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO order_items "
                         "(order_id, product_id, variant_id, "
                          "unit_price_minor, qty_milli, discount_minor, "
                          "tax_minor, total_line_minor, cogs_khr) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO order_items "
                         "(order_id, product_id, variant_id, "
                          "unit_price_minor, qty_milli, discount_minor, "
                          "tax_minor, total_line_minor, cogs_khr) "
                         "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9);",
    };
return sql_exec(db, q[db->lang],
        sql_field_val(&oi_fields.items[8], values[8]),
        sql_field_val(&oi_fields.items[0], values[0]),
        sql_field_val(&oi_fields.items[1], values[1]),
        sql_field_val(&oi_fields.items[2], values[2]),
        sql_field_val(&oi_fields.items[3], values[3]),
        sql_field_val(&oi_fields.items[6], values[6]),
        sql_field_val(&oi_fields.items[7], values[7]),
        sql_field_val(&oi_fields.items[4], values[4]),
        sql_field_val(&oi_fields.items[5], values[5]));
}

// cogs_khr/discount_minor/tax_minor are not form columns -> skipped
// (they keep their stored values).
static bool update_order_item(db_t *db, String_View *values, size_t count,
                              String_View id)
{
    if (count < oi_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE order_items SET "
                         "product_id = COALESCE(NULLIF(?, ''), product_id), "
                         "variant_id = COALESCE(NULLIF(?, ''), variant_id), "
                         "unit_price_minor = COALESCE(?, unit_price_minor), "
                         "qty_milli = COALESCE(?, qty_milli), "
                         "total_line_minor = COALESCE(?, total_line_minor) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE order_items SET "
                         "product_id = COALESCE(NULLIF(?, ''), product_id), "
                         "variant_id = COALESCE(NULLIF(?, ''), variant_id), "
                         "unit_price_minor = COALESCE(?, unit_price_minor), "
                         "qty_milli = COALESCE(?, qty_milli), "
                         "total_line_minor = COALESCE(?, total_line_minor) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE order_items SET "
                         "product_id = COALESCE(NULLIF($1, ''), product_id), "
                         "variant_id = COALESCE(NULLIF($2, ''), variant_id), "
                         "unit_price_minor = COALESCE($3, unit_price_minor), "
                         "qty_milli = COALESCE($4, qty_milli), "
                         "total_line_minor = COALESCE($5, total_line_minor) "
                         "WHERE id = $6;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]), sql_null_if_empty(values[1]),
        sql_null_or_int(values[2]), sql_null_or_int(values[3]),
        sql_null_or_int(values[4]), SQL_SV(id));
}

static bool soft_delete_order_item(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE order_items "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE order_items SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE order_items SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static bool restore_order_item(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE order_items SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE order_items SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE order_items SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

SERVE_CREATE(pos_order_items, order_item, oi_fields)
SERVE_UPDATE(pos_order_items, order_item, oi_fields)
SERVE_SOFT_DELETE(pos_order_items, order_item)
