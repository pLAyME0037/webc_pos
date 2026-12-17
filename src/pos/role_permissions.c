#include "role_permissions.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

enum {
    RP_PERMISSION_ID, RP_ROLE_ID, RP_COUNT
};

static const Sql_Fields rp_fields = SQL_FIELDS_INIT(

    [RP_PERMISSION_ID] = { "permission_id", SQLF_TEXT },
    [RP_ROLE_ID] = { "role_id", FLD_OPT|SQLF_NULL_EMPTY },

);



// =========================================================================
// role_permissions rows: created/edited from the /pos/roles Permissions
// child tab (role_id rides the form's query string). UNIQUE(role_id,
// permission_id) -- a duplicate grant fails loudly (500).
// =========================================================================

static bool create_role_permission(db_t *db, String_View *values,
                                   size_t count)
{
    if (count < rp_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO role_permissions (role_id, permission_id) "
                         "VALUES (?, ?);",
        [SQL_MYSQL]    = "INSERT INTO role_permissions (role_id, permission_id) "
                         "VALUES (?, ?);",
        [SQL_POSTGRES] = "INSERT INTO role_permissions (role_id, permission_id) "
                         "VALUES ($1, $2);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&rp_fields.items[RP_ROLE_ID], values[1]),
        sql_field_val(&rp_fields.items[RP_PERMISSION_ID], values[0]));
}

// The grant row's permission can be re-pointed; the role never moves (it
// is the child fk, re-sent unchanged in the query string).
static bool update_role_permission(db_t *db, String_View *values,
                                   size_t count, String_View id)
{
    if (count < rp_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE role_permissions SET "
                         "permission_id = COALESCE(NULLIF(?, ''), permission_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE role_permissions SET "
                         "permission_id = COALESCE(NULLIF(?, ''), permission_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE role_permissions SET "
                         "permission_id = COALESCE(NULLIF($1, ''), permission_id) "
                         "WHERE id = $2;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(id));
}

static bool soft_delete_role_permission(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE role_permissions "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE role_permissions SET deleted_at = UTC_TIMESTAMP() "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE role_permissions SET deleted_at = now() "
                         "WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_role_permission(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE role_permissions "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE role_permissions "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE role_permissions "
                         "SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

SERVE_CREATE(pos_role_permissions, role_permission, rp_fields)
SERVE_UPDATE(pos_role_permissions, role_permission, rp_fields)
SERVE_SOFT_DELETE(pos_role_permissions, role_permission)
