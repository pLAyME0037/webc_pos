#include "permissions.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields prm_fields = SQL_FIELDS_INIT(
    { "perm_code",   SQLF_TEXT },
    { "perm_name",   FLD_NONEMPTY|SQLF_TEXT },
    { "module_name", SQLF_TEXT },
);

// =========================================================================
// /pos/permissions: permission catalogue, master-only. created_at is the
// real-but-unbound opt slot (SERVE_* needs a non-empty opt array under
// -pedantic); it rides its column default like everywhere else.
// =========================================================================

// DB mutations only -- list loading lives in the master_child engine.
static bool create_permission(db_t *db, String_View *values, size_t count) {
    if (count < prm_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO permissions (perm_code, perm_name, "
                         "module_name) VALUES (?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO permissions (perm_code, perm_name, "
                         "module_name) VALUES (?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO permissions (perm_code, perm_name, "
                         "module_name) VALUES ($1, $2, $3);",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]));
}

static bool update_permission(db_t *db, String_View *values, size_t count,
                              String_View id)
{
    if (count < prm_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE permissions SET "
                         "perm_code = COALESCE(NULLIF(?, ''), perm_code), "
                         "perm_name = COALESCE(NULLIF(?, ''), perm_name), "
                         "module_name = COALESCE(NULLIF(?, ''), module_name) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE permissions SET "
                         "perm_code = COALESCE(NULLIF(?, ''), perm_code), "
                         "perm_name = COALESCE(NULLIF(?, ''), perm_name), "
                         "module_name = COALESCE(NULLIF(?, ''), module_name) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE permissions SET "
                         "perm_code = COALESCE(NULLIF($1, ''), perm_code), "
                         "perm_name = COALESCE(NULLIF($2, ''), perm_name), "
                         "module_name = COALESCE(NULLIF($3, ''), module_name) "
                         "WHERE id = $4;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(id));
}

static bool soft_delete_permission(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE permissions "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE permissions SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE permissions SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_permission(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE permissions SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE permissions SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE permissions SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_permissions(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "permissions",
        .title          = "Permissions",
        .id_column      = "id",
        .crud_path      = "/pos/permissions",
        .cols           = MD_COLS(
            { .name = "perm_code",   .label = "Code",   .flags = COL_TYPE_TEXT },
            { .name = "perm_name",   .label = "Name",   .flags = COL_TYPE_TEXT },
            { .name = "module_name", .label = "Module", .flags = COL_TYPE_TEXT },
            { .name = "created_at",  .label = "Since",  .flags = COL_TYPE_DATE | MD_COL_COMPUTED },
        ),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_permissions, permission, prm_fields)
SERVE_UPDATE(pos_permissions, permission, prm_fields)
SERVE_SOFT_DELETE(pos_permissions, permission)
