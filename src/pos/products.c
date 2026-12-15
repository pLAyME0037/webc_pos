#include "products.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/pos/product_images.h"
#include "src/http/utils.h"

// =========================================================================
// /pos/products: name + codes cell + prices cell + category/type FKs.
// Three child tabs: product_variants, inventory_stocks, product_images.
// =========================================================================

MD_Column md_products_columns[] = {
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
};
const size_t md_products_columns_count = ARRAY_LEN(md_products_columns);

// Products as a child tab under /pos/categories: category_id is the
// fk_column (query string), so it is not a column here.
MD_Column md_products_child_columns[] = {
    { .name = "name", .label = "Product", .flags = COL_TYPE_TEXT },
    MD_STACK("Codes",
        MD_FIELD("sku", "SKU", COL_TYPE_TEXT),
        MD_FIELD("barcode", "Barcode", COL_TYPE_TEXT | MD_COL_NULLABLE)
    ),
    MD_STACK("Prices",
        MD_FIELD("base_price_minor", "Base Price", COL_TYPE_NUM),
        MD_FIELD("cost_price_minor", "Cost Price", COL_TYPE_NUM),
        MD_FIELD("tax_rate_bps", "Tax Rate", COL_TYPE_NUM)
    ),
};
const size_t md_products_child_columns_count = ARRAY_LEN(md_products_child_columns);

// Child tab shapes (view-local): variants and stock rows under a product.
static MD_Column md_pos_variant_columns[] = {
    { .name = "variant_name", .label = "Variant", .flags = COL_TYPE_TEXT },
    { .name = "sku", .label = "SKU", .flags = COL_TYPE_TEXT },
    { .name = "price_delta_minor", .label = "\xCE\x94 Price", .flags = COL_TYPE_NUM },
    { .name = "attributes", .label = "Attributes", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
};

static MD_Column md_pos_stock_child_columns[] = {
    { .name = "org_unit_id", .label = "Org", .flags = COL_TYPE_FK_SELECT,
 .fk_table = "org_units", .fk_label = "ou_name" },
    { .name = "variant_id", .label = "Variant", .flags = COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
 .fk_table = "product_variants",
      .fk_label = "variant_name" },
    { .name = "quantity_milli", .label = "Qty", .flags = COL_TYPE_NUM },
};

// Pictures child tab: fixed kind enum (shared with the server-side
// validator in product_images.c) + caption + upload + display order.
static MD_Column md_pos_picture_columns[] = {
    { .name = "kind", .label = "Type", .flags = COL_TYPE_TEXT,
 .choices = pim_kind_choices },
    { .name = "name", .label = "Name", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
    { .name = "image", .label = "Picture", .flags = COL_TYPE_IMG },
    { .name = "sort_order", .label = "Order", .flags = COL_TYPE_NUM },
};

void serve_pos_products(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "product_variants",
            .title        = "Variants",
            .fk_column    = "product_id",
            .id_column    = "id",
            .crud_path    = "/pos/variants",
            .columns      = md_pos_variant_columns,
            .column_count = ARRAY_LEN(md_pos_variant_columns),
            .soft_delete  = 1,
        }, {
            .table        = "inventory_stocks",
            .title        = "Stock",
            .fk_column    = "product_id",
            .id_column    = "id",
            .crud_path    = "/pos/stocks",
            .columns      = md_pos_stock_child_columns,
            .column_count = ARRAY_LEN(md_pos_stock_child_columns),
            .soft_delete  = 1,
        }, {
            .table        = "product_images",
            .title        = "Pictures",
            .fk_column    = "product_id",
            .id_column    = "id",
            .crud_path    = "/pos/product_images",
            .columns      = md_pos_picture_columns,
            .column_count = ARRAY_LEN(md_pos_picture_columns),
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "products",
        .title          = "Products",
        .id_column      = "id",
        .crud_path      = "/pos/products",
        .columns        = md_products_columns,
        .column_count   = md_products_columns_count,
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
static bool create_product(db_t *db, String_View *fields, size_t count) {
    if (count < 8) return false;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))     return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(fields[0])))   return_defer(false);  // name
    if (!sql_bind(&stmt, 2, SQL_SV(fields[1])))   return_defer(false);  // sku
    if (!sql_bind(&stmt, 3, sql_fgsv(fields[2]))) return_defer(false);  // barcode
    if (!sql_bind(&stmt, 4, sql_num(fields[3])))  return_defer(false);  // base minor
    if (!sql_bind(&stmt, 5, sql_num(fields[4])))  return_defer(false);  // cost minor
    if (!sql_bind(&stmt, 6, sql_num(fields[5])))  return_defer(false);  // tax bps
    if (!sql_bind(&stmt, 7, sql_fgsv(fields[6]))) return_defer(false);  // category_id
    if (!sql_bind(&stmt, 8, sql_fgsv(fields[7]))) return_defer(false);  // type dict
    if (!sql_final_step(&stmt))                   return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

static bool update_product(db_t *db, String_View *fields, size_t count,
                           String_View id)
{
    if (count < 8) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE products SET "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "sku = COALESCE(NULLIF(?, ''), sku), "
                         "barcode = COALESCE(NULLIF(?, ''), barcode), "
                         "base_price_minor = COALESCE(NULLIF(?, ''), "
                         "base_price_minor), "
                         "cost_price_minor = COALESCE(NULLIF(?, ''), "
                         "cost_price_minor), "
                         "tax_rate_bps = COALESCE(NULLIF(?, ''), "
                         "tax_rate_bps), "
                         "category_id = COALESCE(NULLIF(?, ''), category_id), "
                         "product_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "product_type_dict_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE products SET "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "sku = COALESCE(NULLIF(?, ''), sku), "
                         "barcode = COALESCE(NULLIF(?, ''), barcode), "
                         "base_price_minor = COALESCE(NULLIF(?, ''), "
                         "base_price_minor), "
                         "cost_price_minor = COALESCE(NULLIF(?, ''), "
                         "cost_price_minor), "
                         "tax_rate_bps = COALESCE(NULLIF(?, ''), "
                         "tax_rate_bps), "
                         "category_id = COALESCE(NULLIF(?, ''), category_id), "
                         "product_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "product_type_dict_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE products SET "
                         "name = COALESCE(NULLIF($1, ''), name), "
                         "sku = COALESCE(NULLIF($2, ''), sku), "
                         "barcode = COALESCE(NULLIF($3, ''), barcode), "
                         "base_price_minor = COALESCE(NULLIF($4, ''), "
                         "base_price_minor), "
                         "cost_price_minor = COALESCE(NULLIF($5, ''), "
                         "cost_price_minor), "
                         "tax_rate_bps = COALESCE(NULLIF($6, ''), "
                         "tax_rate_bps), "
                         "category_id = COALESCE(NULLIF($7, ''), category_id), "
                         "product_type_dict_id = COALESCE(NULLIF($8, ''), "
                         "product_type_dict_id) "
                         "WHERE id = $9;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    for (int i = 1; i <= 8; ++i) {
        if (!sql_bind(&stmt, i, SQL_SV(fields[i - 1]))) return_defer(false);
    }
    if (!sql_bind(&stmt, 9, SQL_SV(id)))  return_defer(false);
    if (!sql_final_step(&stmt))           return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(id)))      return_defer(false);
    if (!sql_final_step(&stmt))               return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

static bool restore_product(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE products SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE products SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE products SET deleted_at = NULL WHERE id = $1;",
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

static const char *prd_fields[] = { "name", "sku" };
static const char *prd_opt_fields[] = {
    "barcode", "base_price_minor", "cost_price_minor", "tax_rate_bps",
    "category_id", "product_type_dict_id",
};
SERVE_CREATE(pos_products, product, prd_fields, prd_opt_fields)
SERVE_UPDATE(pos_products, product, prd_fields, prd_opt_fields)
SERVE_SOFT_DELETE(pos_products, product)
