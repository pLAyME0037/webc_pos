#include "user_roles.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields rm_fields = SQL_FIELDS_INIT(
    { "user_id", SQLF_NULL_EMPTY },
    { "role_id", FLD_OPT|SQLF_NULL_EMPTY },

);

static const Sql_Fields ur_fields = SQL_FIELDS_INIT(
    { "role_id", SQLF_TEXT },
    { "user_id", FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// user_roles rows: created/edited from the /pos/users Roles child tab
// (user_id rides the form's query string). UNIQUE(user_id, role_id) --
// a duplicate link fails loudly (500).
// =========================================================================

static bool create_user_role(db_t *db, String_View *values, size_t count) {
    if (count < ur_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO user_roles (user_id, role_id) "
                         "VALUES (?, ?);",
        [SQL_MYSQL]    = "INSERT INTO user_roles (user_id, role_id) "
                         "VALUES (?, ?);",
        [SQL_POSTGRES] = "INSERT INTO user_roles (user_id, role_id) "
                         "VALUES ($1, $2);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&ur_fields.items[1], values[1]),
        sql_field_val(&ur_fields.items[0], values[0]));
}

// The link row's role can be re-pointed; the user never moves (it is
// the child fk, re-sent unchanged in the query string).
static bool update_user_role(db_t *db, String_View *values, size_t count,
                             String_View id)
{
    if (count < ur_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE user_roles SET "
                         "role_id = COALESCE(NULLIF(?, ''), role_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE user_roles SET "
                         "role_id = COALESCE(NULLIF(?, ''), role_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE user_roles SET "
                         "role_id = COALESCE(NULLIF($1, ''), role_id) "
                         "WHERE id = $2;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(id));
}

static bool soft_delete_user_role(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE user_roles "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE user_roles SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE user_roles SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_user_role(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE user_roles SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE user_roles SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE user_roles SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

SERVE_CREATE(pos_user_roles, user_role, ur_fields)
SERVE_UPDATE(pos_user_roles, user_role, ur_fields)
SERVE_SOFT_DELETE(pos_user_roles, user_role)

// ---- /pos/role_members: the same link seen from /pos/roles ----------------
// The body/query split mirrors this view: user_id is a body column and
// role_id rides the query string. SERVE_EXTRACT_FIELDS is body-only (a
// missing key is a 400), so the two views cannot share one fields array.
static bool create_role_member(db_t *db, String_View *values, size_t count) {
    if (count < rm_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO user_roles (user_id, role_id) "
                         "VALUES (?, ?);",
        [SQL_MYSQL]    = "INSERT INTO user_roles (user_id, role_id) "
                         "VALUES (?, ?);",
        [SQL_POSTGRES] = "INSERT INTO user_roles (user_id, role_id) "
                         "VALUES ($1, $2);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&rm_fields.items[0], values[0]),
        sql_field_val(&rm_fields.items[1], values[1]));
}

// Only the user can move here; role is the child fk (query echo).
static bool update_role_member(db_t *db, String_View *values, size_t count,
                                   String_View id)
{
    if (count < rm_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE user_roles SET "
                         "user_id = COALESCE(NULLIF(?, ''), user_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE user_roles SET "
                         "user_id = COALESCE(NULLIF(?, ''), user_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE user_roles SET "
                         "user_id = COALESCE(NULLIF($1, ''), user_id) "
                         "WHERE id = $2;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(id));
}

SERVE_CREATE(pos_role_members, role_member, rm_fields)
SERVE_UPDATE(pos_role_members, role_member, rm_fields)
SERVE_SOFT_DELETE(pos_role_members, user_role)
