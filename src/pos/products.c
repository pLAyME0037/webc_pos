#include "products.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/product_images.h"
#include "src/http/utils.h"

static const Sql_Fields prd_fields = SQL_FIELDS_INIT(
    { "name",                 SQLF_TEXT },
    { "sku",                  SQLF_TEXT },
    { "barcode",              FLD_OPT|SQLF_NULL_EMPTY },
    { "base_price_minor",     FLD_OPT|SQLF_INT0 },
    { "cost_price_minor",     FLD_OPT|SQLF_INT0 },
    { "tax_rate_bps",         FLD_OPT|SQLF_INT0 },
    { "category_id",          FLD_OPT|SQLF_NULL_EMPTY },
    { "product_type_dict_id", FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// /pos/products: name + codes cell + prices cell + category/type FKs.
// Three child tabs: product_variants, inventory_stocks, product_images.
// =========================================================================

MD_Columns md_products_columns = MD_COLS_INIT(
    MD_INPUT_SELECT("name", "Product Name", COL_TYPE_INPUT_SELECT),
    MD_STACK("Codes",
        MD_FIELD("sku", "SKU", COL_TYPE_TEXT),
        MD_FIELD("barcode", "Barcode", COL_TYPE_TEXT | MD_COL_NULLABLE)
    ),
    MD_STACK("Prices",
        MD_FIELD("base_price_minor", "Base Price", COL_TYPE_NUM),
        MD_FIELD("cost_price_minor", "Cost Price", COL_TYPE_NUM),
        MD_FIELD("tax_rate_bps", "Tax Rate", COL_TYPE_NUM)
    ),
    MD_FK("category_id", "Category", "categories", "name", COL_TYPE_INPUT_SELECT),
    MD_FK("product_type_dict_id", "Type", "dictionaries", "label", COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
          .fk_where = "category = 'PRODUCT_TYPE'"),
);

// Products as a child tab under /pos/categories: category_id is the
// fk_column (query string), so it is not a column here.
MD_Columns md_products_child_columns = MD_COLS_INIT(
    MD_FIELD("name", "Product", COL_TYPE_TEXT),
    MD_STACK("Codes",
        MD_FIELD("sku", "SKU", COL_TYPE_TEXT),
        MD_FIELD("barcode", "Barcode", COL_TYPE_TEXT | MD_COL_NULLABLE)
    ),
    MD_STACK("Prices",
        MD_FIELD("base_price_minor", "Base Price", COL_TYPE_NUM),
        MD_FIELD("cost_price_minor", "Cost Price", COL_TYPE_NUM),
        MD_FIELD("tax_rate_bps", "Tax Rate", COL_TYPE_NUM)
    ),
);

void serve_pos_products(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "product_variants",
            .title        = "Variants",
            .fk_column    = "product_id",
            .id_column    = "id",
            .crud_path    = "/pos/variants",
            .cols         = MD_COLS(
                MD_FIELD("variant_name", "Variant", COL_TYPE_TEXT),
                MD_FIELD("sku", "SKU", COL_TYPE_TEXT),
                MD_FIELD("price_delta_minor", "\xCE\x94 Price", COL_TYPE_NUM),
                MD_FIELD("attributes", "Attributes", COL_TYPE_TEXT | MD_COL_NULLABLE),
            ),
            .soft_delete  = 1,
        }, {
            .table        = "inventory_stocks",
            .title        = "Stock",
            .fk_column    = "product_id",
            .id_column    = "id",
            .crud_path    = "/pos/stocks",
            .cols         = MD_COLS(
                MD_FK("org_unit_id", "Org", "org_units", "ou_name", COL_TYPE_FK_SELECT),
                MD_FK("variant_id", "Variant", "product_variants", "variant_name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
                MD_FIELD("quantity_milli", "Qty", COL_TYPE_NUM),
            ),
            .soft_delete  = 1,
        }, {
            .table        = "product_images",
            .title        = "Pictures",
            .fk_column    = "product_id",
            .id_column    = "id",
            .crud_path    = "/pos/product_images",
            .cols         = MD_COLS(
                MD_CHOICE("kind", "Type", pim_kind_choices, COL_TYPE_TEXT),
                MD_FIELD("name", "Name", COL_TYPE_TEXT | MD_COL_NULLABLE),
                MD_FIELD("image", "Picture", COL_TYPE_IMG),
                MD_FIELD("sort_order", "Order", COL_TYPE_NUM),
            ),
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "products",
        .title          = "Products",
        .id_column      = "id",
        .crud_path      = "/pos/products",
        .cols           = md_products_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

// DB mutations only -- list loading lives in the master_child engine.
// One handler serves both views of products (master + child under a
// category): fields = body keys both forms carry, everything else is an
// opt (body first, then the child form's ?category_id= query).
static bool create_product(db_t *db, String_View *values, size_t count) {
    if (count < prd_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO products "
                         "(name, sku, barcode, base_price_minor, "
                          "cost_price_minor, tax_rate_bps, category_id, "
                          "product_type_dict_id) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO products "
                         "(name, sku, barcode, base_price_minor, "
                          "cost_price_minor, tax_rate_bps, category_id, "
                          "product_type_dict_id) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO products "
                         "(name, sku, barcode, base_price_minor, "
                          "cost_price_minor, tax_rate_bps, category_id, "
                          "product_type_dict_id) "
                         "VALUES ($1, $2, $3, $4, $5, $6, $7, $8);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&prd_fields.items[0], values[0]),
        sql_field_val(&prd_fields.items[1], values[1]),
        sql_field_val(&prd_fields.items[2], values[2]),
        sql_field_val(&prd_fields.items[3], values[3]),
        sql_field_val(&prd_fields.items[4], values[4]),
        sql_field_val(&prd_fields.items[5], values[5]),
        sql_field_val(&prd_fields.items[6], values[6]),
        sql_field_val(&prd_fields.items[7], values[7]));
}

static bool update_product(db_t *db, String_View *values, size_t count,
                           String_View id)
{
    if (count < prd_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE products SET "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "sku = COALESCE(NULLIF(?, ''), sku), "
                         "barcode = COALESCE(NULLIF(?, ''), barcode), "
                         "base_price_minor = COALESCE(?,base_price_minor), "
                         "cost_price_minor = COALESCE(?, cost_price_minor), "
                         "tax_rate_bps = COALESCE(?, tax_rate_bps), "
                         "category_id = COALESCE(NULLIF(?, ''), category_id), "
                         "product_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "product_type_dict_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE products SET "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "sku = COALESCE(NULLIF(?, ''), sku), "
                         "barcode = COALESCE(NULLIF(?, ''), barcode), "
                         "base_price_minor = COALESCE(?, base_price_minor), "
                         "cost_price_minor = COALESCE(?, cost_price_minor), "
                         "tax_rate_bps = COALESCE(?, tax_rate_bps), "
                         "category_id = COALESCE(NULLIF(?, ''), category_id), "
                         "product_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "product_type_dict_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE products SET "
                         "name = COALESCE(NULLIF($1, ''), name), "
                         "sku = COALESCE(NULLIF($2, ''), sku), "
                         "barcode = COALESCE(NULLIF($3, ''), barcode), "
                         "base_price_minor = COALESCE($4, base_price_minor), "
                         "cost_price_minor = COALESCE($5, cost_price_minor), "
                         "tax_rate_bps = COALESCE($6, tax_rate_bps), "
                         "category_id = COALESCE(NULLIF($7, ''), category_id), "
                         "product_type_dict_id = COALESCE(NULLIF($8, ''), "
                         "product_type_dict_id) "
                         "WHERE id = $9;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        sql_null_or_int(values[3]),
        sql_null_or_int(values[4]),
        sql_null_or_int(values[5]),
        SQL_SV(values[6]),
        SQL_SV(values[7]),
        SQL_SV(id));
}

static bool soft_delete_product(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE products "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE products SET deleted_at = UTC_TIMESTAMP() "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE products SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_product(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE products SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE products SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE products SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

SERVE_CREATE(pos_products, product, prd_fields)
SERVE_UPDATE(pos_products, product, prd_fields)
SERVE_SOFT_DELETE(pos_products, product)
