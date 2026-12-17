#include "org.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/pos/pos.h"     // md_pos_users_columns (users child tab)
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields org_fields = SQL_FIELDS_INIT(
    { "ou_code", SQLF_TEXT },
    { "ou_name", SQLF_TEXT },
    { "parent_id", FLD_OPT|SQLF_NULL_EMPTY },
    { "ou_type_dict_id", FLD_OPT|SQLF_NULL_EMPTY },
    { "metadata", FLD_OPT|SQLF_NULL_EMPTY },
);

MD_Columns md_org_columns = MD_COLS_INIT(
    { .name = "ou_code", .label = "Code", .flags = COL_TYPE_TEXT },
    { .name = "ou_name", .label = "Name", .flags = COL_TYPE_TEXT },
    MD_FK("ou_type_dict_id", "Type", "dictionaries", "label", COL_TYPE_FK_SELECT | MD_COL_NULLABLE, 
          .fk_where = "category = 'ORG_TYPE'"),
    MD_FK("parent_id", "Parent", "org_units", "ou_name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
);

// DB mutations only -- list loading lives in the master_child engine.
static bool create_org_unit(db_t *db, String_View *values, size_t count) {
    if (count < org_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO org_units "
                         "(parent_id, ou_code, ou_name, ou_type_dict_id, "
                          "metadata) VALUES (?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO org_units "
                         "(parent_id, ou_code, ou_name, ou_type_dict_id, "
                          "metadata) VALUES (?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO org_units "
                         "(parent_id, ou_code, ou_name, ou_type_dict_id, "
                          "metadata) VALUES ($1, $2, $3, $4, $5);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&org_fields.items[2], values[2]),
        sql_field_val(&org_fields.items[0], values[0]),
        sql_field_val(&org_fields.items[1], values[1]),
        sql_field_val(&org_fields.items[3], values[3]),
        sql_field_val(&org_fields.items[4], values[4]));
}

// metadata is not a form column -> not UPDATEd.
static bool update_org_unit(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < org_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE org_units SET "
                         "ou_code = COALESCE(NULLIF(?, ''), ou_code), "
                         "ou_name = COALESCE(NULLIF(?, ''), ou_name), "
                         "parent_id = COALESCE(NULLIF(?, ''), parent_id), "
                         "ou_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "ou_type_dict_id) WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE org_units SET "
                         "ou_code = COALESCE(NULLIF(?, ''), ou_code), "
                         "ou_name = COALESCE(NULLIF(?, ''), ou_name), "
                         "parent_id = COALESCE(NULLIF(?, ''), parent_id), "
                         "ou_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "ou_type_dict_id) WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE org_units SET "
                         "ou_code = COALESCE(NULLIF($1, ''), ou_code), "
                         "ou_name = COALESCE(NULLIF($2, ''), ou_name), "
                         "parent_id = COALESCE(NULLIF($3, ''), parent_id), "
                         "ou_type_dict_id = COALESCE(NULLIF($4, ''), "
                         "ou_type_dict_id) WHERE id = $5;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        sql_null_if_empty(values[2]),
        sql_null_if_empty(values[3]),
        SQL_SV(id));
}

static bool soft_delete_org_unit(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE org_units "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE org_units SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE org_units SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_org_unit(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE org_units SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE org_units SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE org_units SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_org(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table       = "users",
            .title       = "Users",
            .fk_column   = "org_unit_id",
            .id_column   = "id",
            .crud_path   = "/pos/users",
            .cols        = md_pos_users_columns,
            .soft_delete = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "org_units",
        .title          = "Org Units",
        .id_column      = "id",
        .crud_path      = "/pos/org",
        .cols           = md_org_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}


SERVE_CREATE(pos_org, org_unit, org_fields)
SERVE_UPDATE(pos_org, org_unit, org_fields)
SERVE_SOFT_DELETE(pos_org, org_unit)
