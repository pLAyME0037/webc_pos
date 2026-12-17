#include "variants.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields var_fields = SQL_FIELDS_INIT(
    { "variant_name",      SQLF_TEXT },
    { "sku",               SQLF_TEXT },
    { "price_delta_minor", FLD_OPT|SQLF_INT0 },
    { "attributes", FLD_OPT|SQLF_NULL_EMPTY },
    { "product_id", FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// product_variants rows: created/edited from the /pos/products child tab
// (product_id rides the form's query string); soft-deletable like every
// POS entity.
// =========================================================================

static bool create_pos_variant(db_t *db, String_View *values, size_t count) {
    if (count < var_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO product_variants "
                         "(variant_name, sku, price_delta_minor, attributes, "
                          "product_id) VALUES (?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO product_variants "
                         "(variant_name, sku, price_delta_minor, attributes, "
                          "product_id) VALUES (?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO product_variants "
                         "(variant_name, sku, price_delta_minor, attributes, "
                          "product_id) VALUES ($1, $2, $3, $4, $5);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&var_fields.items[0], values[0]),
        sql_field_val(&var_fields.items[1], values[1]),
        sql_field_val(&var_fields.items[2], values[2]),
        sql_field_val(&var_fields.items[3], values[3]),
        sql_field_val(&var_fields.items[4], values[4]));
}

// product_id is intentionally not UPDATEd: the fk never changes, and a
// master-side edit of the product must not touch it either.
static bool update_pos_variant(db_t *db, String_View *values, size_t count,
                               String_View id)
{
    if (count < 4) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE product_variants SET "
                         "variant_name = COALESCE(NULLIF(?, ''), variant_name), "
                         "sku = COALESCE(NULLIF(?, ''), sku), "
                         "price_delta_minor = COALESCE(?, price_delta_minor), "
                         "attributes = COALESCE(NULLIF(?, ''), attributes) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE product_variants SET "
                         "variant_name = COALESCE(NULLIF(?, ''), variant_name), "
                         "sku = COALESCE(NULLIF(?, ''), sku), "
                         "price_delta_minor = COALESCE(?, price_delta_minor), "
                         "attributes = COALESCE(NULLIF(?, ''), attributes) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE product_variants SET "
                         "variant_name = COALESCE(NULLIF($1, ''), variant_name), "
                         "sku = COALESCE(NULLIF($2, ''), sku), "
                         "price_delta_minor = COALESCE($3, price_delta_minor), "
                         "attributes = COALESCE(NULLIF($4, ''), attributes) "
                         "WHERE id = $5;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        sql_null_or_int(values[2]),
        SQL_SV(values[3]),
        SQL_SV(id));
}

static bool soft_delete_pos_variant(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE product_variants "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE product_variants "
                         "SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE product_variants "
                         "SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_pos_variant(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE product_variants "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE product_variants "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE product_variants "
                         "SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

SERVE_CREATE(pos_variants, pos_variant, var_fields)
SERVE_UPDATE(pos_variants, pos_variant, var_fields)
SERVE_SOFT_DELETE(pos_variants, pos_variant)
