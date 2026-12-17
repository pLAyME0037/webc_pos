#include "categories.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/products.h"
#include "src/http/utils.h"

static const Sql_Fields cat_fields = SQL_FIELDS_INIT(
    { "cat_code",  SQLF_TEXT },
    { "name",      SQLF_TEXT },
    { "parent_id", FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// /pos/categories: code + name + self-FK parent, products as child tab.
// =========================================================================

MD_Columns md_categories_columns = MD_COLS_INIT(
    MD_FIELD("cat_code", "Code", COL_TYPE_TEXT),
    MD_FIELD("name", "Name", COL_TYPE_TEXT),
    MD_FK("parent_id", "Parent", "categories", "name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_FIELD("created_at", "Created", COL_TYPE_DATE | MD_COL_COMPUTED),
);

// DB mutations only -- list loading lives in the master_child engine.
static bool create_category(db_t *db, String_View *values, size_t count) {
    if (count < cat_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO categories "
                         "(cat_code, name, parent_id) VALUES (?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO categories "
                         "(cat_code, name, parent_id) VALUES (?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO categories "
                         "(cat_code, name, parent_id) VALUES ($1, $2, $3);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&cat_fields.items[0], values[0]),
        sql_field_val(&cat_fields.items[1], values[1]),
        sql_field_val(&cat_fields.items[2], values[2]));
}

// COALESCE(NULLIF(?,''), col): empty keeps the stored value, so a form
// that does not carry a column (child edits) cannot blank it.
static bool update_category(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < cat_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE categories SET "
                         "cat_code = COALESCE(NULLIF(?, ''), cat_code), "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "parent_id = COALESCE(NULLIF(?, ''), parent_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE categories SET "
                         "cat_code = COALESCE(NULLIF(?, ''), cat_code), "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "parent_id = COALESCE(NULLIF(?, ''), parent_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE categories SET "
                         "cat_code = COALESCE(NULLIF($1, ''), cat_code), "
                         "name = COALESCE(NULLIF($2, ''), name), "
                         "parent_id = COALESCE(NULLIF($3, ''), parent_id) "
                         "WHERE id = $4;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(id));
}

static bool soft_delete_category(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE categories "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE categories SET deleted_at = UTC_TIMESTAMP() "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE categories SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_category(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE categories SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE categories SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE categories SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool delete_category(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "DELETE FROM categories WHERE id = ?;",
        [SQL_MYSQL]    = "DELETE FROM categories WHERE id = ?;",
        [SQL_POSTGRES] = "DELETE FROM categories WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_categories(Serve_Context *sc) {
    // Products under a category: fk = category_id arrives in the query
    // string of the child create form (handlers in products.c).
    MD_ChildTab children[] = {
        {
            .table        = "products",
            .title        = "Products",
            .fk_column    = "category_id",
            .id_column    = "id",
            .crud_path    = "/pos/products",
            .cols         = md_products_child_columns,
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "categories",
        .title          = "Categories",
        .id_column      = "id",
        .crud_path      = "/pos/categories",
        .cols           = md_categories_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

// The SERVE_* macros require an opt array; parent_id is read from the
// body (the only form that writes categories) or the query string.
SERVE_CREATE(pos_categories, category, cat_fields)
SERVE_UPDATE(pos_categories, category, cat_fields)
SERVE_SOFT_DELETE(pos_categories, category)
SERVE_DELETE(pos_categories, category)

