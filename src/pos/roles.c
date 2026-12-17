#include "roles.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

enum {
    ROL_ROLE_CODE, ROL_ROLE_NAME, ROL_ORG_UNIT_ID, ROL_DESCRIPTION,
    ROL_COUNT
};

static const Sql_Fields rol_fields = SQL_FIELDS_INIT(
    { "role_code",    SQLF_TEXT },
    { "role_name",    SQLF_TEXT },
    { "org_unit_id",  FLD_OPT|SQLF_NULL_EMPTY },
    { "description",  FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// /pos/roles: role_code + role_name + org FK + description.
// Children: role_permissions (fk role_id) and user_roles (fk role_id --
// the same handlers as the /pos/users Roles tab; the fk simply rides a
// different query key). Note: no soft-delete cascade from roles in the
// schema -- deleted links stay live and are hidden by the trash filter.
// =========================================================================

MD_Columns md_roles_columns = MD_COLS_INIT(
    {
        .name     = "role_code",
        .label    = "Code",
        .flags = COL_TYPE_TEXT
    }, {
        .name     = "role_name",
        .label    = "Name",
        .flags = COL_TYPE_TEXT
    }, {
        .name     = "org_unit_id",
        .label    = "Org",
        .flags = COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
        .fk_table = "org_units",
        .fk_label = "ou_name"
    }, {
        .name     = "description",
        .label    = "Description",
        .flags = COL_TYPE_TEXT | MD_COL_NULLABLE
    },
);

// DB mutations only -- list loading lives in the master_child engine.
static bool create_role(db_t *db, String_View *values, size_t count) {
    if (count < rol_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO roles "
                         "(org_unit_id, role_code, role_name, description) "
                         "VALUES (?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO roles "
                         "(org_unit_id, role_code, role_name, description) "
                         "VALUES (?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO roles "
                         "(org_unit_id, role_code, role_name, description) "
                         "VALUES ($1, $2, $3, $4);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&rol_fields.items[ROL_ORG_UNIT_ID],  values[2]),
        sql_field_val(&rol_fields.items[ROL_ROLE_CODE],    values[0]),
        sql_field_val(&rol_fields.items[ROL_ROLE_NAME],    values[1]),
        sql_field_val(&rol_fields.items[ROL_DESCRIPTION], values[3]));
}

static bool update_role(db_t *db, String_View *values, size_t count,
                        String_View id)
{
    if (count < rol_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE roles SET "
                         "role_code = COALESCE(NULLIF(?, ''), role_code), "
                         "role_name = COALESCE(NULLIF(?, ''), role_name), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "description = COALESCE(NULLIF(?, ''), description) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE roles SET "
                         "role_code = COALESCE(NULLIF(?, ''), role_code), "
                         "role_name = COALESCE(NULLIF(?, ''), role_name), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "description = COALESCE(NULLIF(?, ''), description) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE roles SET "
                         "role_code = COALESCE(NULLIF($1, ''), role_code), "
                         "role_name = COALESCE(NULLIF($2, ''), role_name), "
                         "org_unit_id = COALESCE(NULLIF($3, ''), org_unit_id), "
                         "description = COALESCE(NULLIF($4, ''), description) "
                         "WHERE id = $5;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(values[3]),
        SQL_SV(id));
}

static bool soft_delete_role(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE roles "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE roles SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE roles SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_role(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE roles SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE roles SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE roles SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

// Child shapes: permission link / user link under a role.
static MD_Columns md_role_permission_columns = MD_COLS_INIT(
    {
        .name     = "permission_id",
        .label    = "Permission",
        .flags = COL_TYPE_FK_SELECT,
        .fk_table = "permissions",
        .fk_label = "perm_name"
    }, {
        .name     = "created_at",
        .label    = "Granted",
        .flags = COL_TYPE_DATE | MD_COL_COMPUTED
    },
);
static MD_Columns md_role_user_columns = MD_COLS_INIT(
    {
        .name     = "user_id",
        .label    = "User",
        .flags = COL_TYPE_FK_SELECT,
        .fk_table = "users",
        .fk_label = "name"
    }, {
        .name     = "created_at",
        .label    = "Linked",
        .flags = COL_TYPE_DATE | MD_COL_COMPUTED
    },
);
void serve_pos_roles(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "role_permissions",
            .title        = "Permissions",
            .fk_column    = "role_id",
            .id_column    = "id",
            .crud_path    = "/pos/role_permissions",
            .cols      = md_role_permission_columns,
            .soft_delete  = 1,
        }, {
            .table        = "user_roles",
            .title        = "Members",
            .fk_column    = "role_id",
            .id_column    = "id",
            .crud_path    = "/pos/role_members",
            .cols      = md_role_user_columns,
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "roles",
        .title          = "Roles",
        .id_column      = "id",
        .crud_path      = "/pos/roles",
        .cols        = md_roles_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_roles, role, rol_fields)
SERVE_UPDATE(pos_roles, role, rol_fields)
SERVE_SOFT_DELETE(pos_roles, role)
