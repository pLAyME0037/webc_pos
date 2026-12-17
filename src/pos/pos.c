#include <string.h>

#include "pos.h"
#include "src/layout/master_child.h"

#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/layout/header.h"
#include "src/layout/footer.h"
#include "src/http/utils.h"

static const Sql_Fields dict_fields = SQL_FIELDS_INIT(
    { "category",   SQLF_TEXT },
    { "code",       SQLF_TEXT },
    { "label",      SQLF_TEXT },
    { "sort_order", FLD_OPT|SQLF_INT0 }
);

static const Sql_Fields usr_fields = SQL_FIELDS_INIT(
    { "phone",             SQLF_TEXT },
    { "first_name",        SQLF_TEXT },
    { "last_name",         SQLF_TEXT },
    { "username",          SQLF_TEXT },
    { "email",             SQLF_TEXT },
    { "profile_pic",       FLD_OPT|SQLF_TEXT },
    { "status",            FLD_OPT|SQLF_TEXT },
    { "customer_id",       FLD_OPT|SQLF_TEXT },
    { "org_unit_id",       FLD_OPT|SQLF_TEXT },
    { "village_id",        FLD_OPT|SQLF_TEXT },
    { "user_type_dict_id", FLD_OPT|SQLF_TEXT },
    { "gender",            FLD_OPT|SQLF_TEXT }
);

// =========================================================================
// /pos/users: avatar cell (profile_pic, name, username) + email.
// Column shapes are separate from the demo md_users_columns so the demo
// pages do not move. 
// =========================================================================

// Avatar/status/activity shapes live inline in md_pos_users_columns
// below (MD_AVATAR/MD_STACK/MD_ACTIVITY): picture + first/last name +
// username + account status, type & gender stack, and the display-only
// activity stamps. Status/gender are INTEGER in storage (0003) - each
// sub-column's read_sql maps them back to the label the form posts.
MD_Columns md_pos_users_columns = MD_COLS_INIT(
    MD_AVATAR("User",
        MD_FIELD("profile_pic", "Photo", COL_TYPE_IMG | MD_COL_NULLABLE),
        MD_FIELD("first_name", "First Name", COL_TYPE_TEXT),
        MD_FIELD("last_name", "Last Name", COL_TYPE_TEXT),
        MD_FIELD("username", "Username", COL_TYPE_TEXT),
        MD_CHOICE("status", "Status", ((const char*[]) {
            "ACTIVE", "INACTIVE", "SUSPENDED", NULL
        }), COL_TYPE_TEXT,
            .read_sql = "CASE status WHEN 1 THEN 'ACTIVE' WHEN 0 THEN 'INACTIVE' ELSE 'SUSPENDED' END")
    ),
    // 0003 GENERATED first_name || ' ' || last_name. The avatar cell already
    // shows the composed name, so a separate `name` column would duplicate
    // the same text and label on every row.
    MD_STACK("Type & Gender",
        MD_CHOICE("gender", "Gender", ((const char*[]) {
            "MALE", "FEMALE", "NON", NULL
        }), COL_TYPE_TEXT,
            .read_sql = "CASE gender WHEN 1 THEN 'MALE' WHEN 0 THEN 'FEMALE' ELSE 'NON' END"),
        MD_FK("user_type_dict_id", "Type", "dictionaries", "label", COL_TYPE_FK_SELECT,
              .fk_where = "category = 'USER_TYPE'")
    ),
    MD_STACK("Contact",
        MD_FIELD("phone", "Phone", COL_TYPE_TEXT),
        MD_FIELD("email", "Email", COL_TYPE_TEXT | MD_COL_NULLABLE),
    ),
    MD_FK("org_unit_id", "Branch", "org_units", "ou_name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_FK_CHAIN("village_id", "Village", "villages", "name_kh",
                COL_TYPE_FK_SELECT | MD_COL_NULLABLE | MD_COL_FK_CASCADE,
        MD_CHAIN("Commune",  "commune_id",  "communes",  "name_kh"),
        MD_CHAIN("District", "district_id", "districts", "name_kh"),
        MD_CHAIN("Province", "province_id", "provinces", "name_kh")),
    MD_ACTIVITY("Activity",
        MD_FIELD("created_at", "Joined", COL_TYPE_DATE),
        MD_FIELD("updated_at", "Edited", COL_TYPE_DATE),
        MD_FIELD("deleted_at", "Deleted", COL_TYPE_DATE)
    ),
);

static bool create_pos_user(db_t *db, String_View *values, size_t count) {
    if (count < usr_fields.count) return false;
    // Plain INSERT (not OR REPLACE): a colliding username/phone must fail
    // loudly instead of silently dropping the other row. Field order is
    // the usr_fields table: required phone/first_name/last_name/
    // username/email, then FLD_OPT profile_pic, status, customer_id,
    // org_unit_id, village_id, user_type_dict_id, gender. phone
    // (values[0]) must be
    // non-empty - the SERVE_* 400 guard enforces it. email/profile_pic/
    // fks store NULL when blank (0007: email is optional, only filled on
    // deliberate account creation); status/gender are the 0003 INTEGER
    // enums: the form posts the label, the CASE stores 1/0/-1, and an
    // absent key falls back to the column default (1 = ACTIVE / MALE).
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO users "
                         "(phone, first_name, last_name, username, email, "
                          "profile_pic, status, customer_id, org_unit_id, "
                          "village_id, user_type_dict_id, gender) "
                         "VALUES (?, ?, ?, ?, NULLIF(?, ''), NULLIF(?, ''), "
                          "CASE NULLIF(?, '') WHEN 'ACTIVE' THEN 1 "
                          "WHEN 'INACTIVE' THEN 0 WHEN 'SUSPENDED' THEN -1 "
                          "ELSE 1 END, "
                          "NULLIF(?, ''), NULLIF(?, ''), NULLIF(?, ''), "
                          "COALESCE(NULLIF(?, ''), 'CUSTOMER'), "
                          "CASE NULLIF(?, '') WHEN 'MALE' THEN 1 "
                          "WHEN 'FEMALE' THEN 0 WHEN 'NON' THEN -1 "
                          "ELSE 1 END);",
        [SQL_MYSQL]    = "INSERT INTO users "
                         "(phone, first_name, last_name, username, email, "
                          "profile_pic, status, customer_id, org_unit_id, "
                          "village_id, user_type_dict_id, gender) "
                         "VALUES (?, ?, ?, ?, NULLIF(?, ''), NULLIF(?, ''), "
                          "CASE NULLIF(?, '') WHEN 'ACTIVE' THEN 1 "
                          "WHEN 'INACTIVE' THEN 0 WHEN 'SUSPENDED' THEN -1 "
                          "ELSE 1 END, "
                          "NULLIF(?, ''), NULLIF(?, ''), NULLIF(?, ''), "
                          "COALESCE(NULLIF(?, ''), 'CUSTOMER'), "
                          "CASE NULLIF(?, '') WHEN 'MALE' THEN 1 "
                          "WHEN 'FEMALE' THEN 0 WHEN 'NON' THEN -1 "
                          "ELSE 1 END);",
        [SQL_POSTGRES] = "INSERT INTO users "
                         "(phone, first_name, last_name, username, email, "
                          "profile_pic, status, customer_id, org_unit_id, "
                          "village_id, user_type_dict_id, gender) "
                         "VALUES ($1, $2, $3, $4, NULLIF($5, ''), NULLIF($6, ''), "
                          "CASE NULLIF($7, '') WHEN 'ACTIVE' THEN 1 "
                          "WHEN 'INACTIVE' THEN 0 WHEN 'SUSPENDED' THEN -1 "
                          "ELSE 1 END, "
                          "NULLIF($8, ''), NULLIF($9, ''), NULLIF($10, ''), "
                          "COALESCE(NULLIF($11, ''), 'CUSTOMER'), "
                          "CASE NULLIF($12, '') WHEN 'MALE' THEN 1 "
                          "WHEN 'FEMALE' THEN 0 WHEN 'NON' THEN -1 "
                          "ELSE 1 END);",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(values[3]),
        SQL_SV(values[4]),
        SQL_SV(values[5]),
        SQL_SV(values[6]),
        SQL_SV(values[7]),
        SQL_SV(values[8]),
        SQL_SV(values[9]),
        SQL_SV(values[10]),
        SQL_SV(values[11]));
}

static bool update_pos_user(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < usr_fields.count) return false;
    // Empty phone/profile_pic/status/fks keep the stored one (same
    // COALESCE rule as /users): a child edit form carries only the shared
    // columns, its fk rides the query string, while a master edit sends
    // both. email is the one contact an edit may clear - it stores NULL
    // (0007: optional, only filled on deliberate account creation).
    // status/gender post their labels; the CASE maps back to the stored
    // 1/0/-1 and an empty key keeps the stored value.
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE users SET phone = COALESCE(NULLIF(?, ''), phone), "
                         "first_name = ?, last_name = ?, username = ?, "
                         "email = NULLIF(?, ''), "
                         "profile_pic = COALESCE(NULLIF(?, ''), profile_pic), "
                         "status = CASE NULLIF(?, '') WHEN 'ACTIVE' THEN 1 "
                          "WHEN 'INACTIVE' THEN 0 WHEN 'SUSPENDED' THEN -1 "
                          "ELSE status END, "
                         "customer_id = COALESCE(NULLIF(?, ''), customer_id), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "village_id = COALESCE(NULLIF(?, ''), village_id), "
                         "user_type_dict_id = COALESCE(NULLIF(?, ''), user_type_dict_id), "
                         "gender = CASE NULLIF(?, '') WHEN 'MALE' THEN 1 "
                          "WHEN 'FEMALE' THEN 0 WHEN 'NON' THEN -1 "
                          "ELSE gender END "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE users SET phone = COALESCE(NULLIF(?, ''), phone), "
                         "first_name = ?, last_name = ?, username = ?, "
                         "email = NULLIF(?, ''), "
                         "profile_pic = COALESCE(NULLIF(?, ''), profile_pic), "
                         "status = CASE NULLIF(?, '') WHEN 'ACTIVE' THEN 1 "
                          "WHEN 'INACTIVE' THEN 0 WHEN 'SUSPENDED' THEN -1 "
                          "ELSE status END, "
                         "customer_id = COALESCE(NULLIF(?, ''), customer_id), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "village_id = COALESCE(NULLIF(?, ''), village_id), "
                         "user_type_dict_id = COALESCE(NULLIF(?, ''), user_type_dict_id), "
                         "gender = CASE NULLIF(?, '') WHEN 'MALE' THEN 1 "
                          "WHEN 'FEMALE' THEN 0 WHEN 'NON' THEN -1 "
                          "ELSE gender END "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE users SET phone = COALESCE(NULLIF($1, ''), phone), "
                         "first_name = $2, last_name = $3, username = $4, "
                         "email = NULLIF($5, ''), "
                         "profile_pic = COALESCE(NULLIF($6, ''), profile_pic), "
                         "status = CASE NULLIF($7, '') WHEN 'ACTIVE' THEN 1 "
                          "WHEN 'INACTIVE' THEN 0 WHEN 'SUSPENDED' THEN -1 "
                          "ELSE status END, "
                         "customer_id = COALESCE(NULLIF($8, ''), customer_id), "
                         "org_unit_id = COALESCE(NULLIF($9, ''), org_unit_id), "
                         "village_id = COALESCE(NULLIF($10, ''), village_id), "
                         "user_type_dict_id = COALESCE(NULLIF($11, ''), user_type_dict_id), "
                         "gender = CASE NULLIF($12, '') WHEN 'MALE' THEN 1 "
                          "WHEN 'FEMALE' THEN 0 WHEN 'NON' THEN -1 "
                          "ELSE gender END "
                         "WHERE id = $13;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(values[3]),
        SQL_SV(values[4]),
        SQL_SV(values[5]),
        SQL_SV(values[6]),
        SQL_SV(values[7]),
        SQL_SV(values[8]),
        SQL_SV(values[9]),
        SQL_SV(values[10]),
        SQL_SV(values[11]),
        SQL_SV(id));
}

// Rows referenced by roles/staff hit FK RESTRICT on a hard delete; with
// soft_delete the UPDATE only stamps deleted_at (cascade trigger covers
// user_roles/system_alerts/customer_interactions).
static bool soft_delete_pos_user(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE users "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE users SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE users SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_pos_user(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE users SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE users SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE users SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_users(Serve_Context *sc) {
    // Children: the editable relations of an account (role links) + its
    // event log (customer_interactions carries user_id). Staff is a
    // master table - it renders only on /pos/staff, never as another
    // table's child (Phase 13).
    MD_ChildTab children[] = {
        {
            .table        = "user_roles",
            .title        = "Roles",
            .fk_column    = "user_id",
            .id_column    = "id",
            .crud_path    = "/pos/user_roles",
            .cols         = MD_COLS(
                MD_FK("role_id", "Roles", "roles", "role_name", COL_TYPE_FK_SELECT),
                MD_FIELD("created_at", "Linked", COL_TYPE_DATE | MD_COL_COMPUTED)),
            .soft_delete  = 1,
        }, {
            .table        = "customer_interactions",
            .title        = "Activity",
            .fk_column    = "user_id",
            .id_column    = "id",
            .crud_path    = "/pos/customer_interactions",
            .cols         = MD_COLS(
                MD_FK("customer_id", "Customer", "customers", "id", COL_TYPE_FK_SELECT|MD_COL_NULLABLE),
                MD_STACK("Event",
                    MD_FK("kind", "Kind", "interaction_kind_dicts", "label", COL_TYPE_FK_SELECT),
                    MD_FIELD("raw_payload", "Payload", COL_TYPE_TEXT)
                ),
                // Same 0015 blame columns as the customer-scoped Activity tab.
                MD_FIELD("visitor_id", "Visitor", COL_TYPE_TEXT|MD_COL_NULLABLE),
                MD_FIELD("source", "Source", COL_TYPE_TEXT),
                MD_FIELD("flags", "Flags", COL_TYPE_NUM),
            ),
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "users",
        .title          = "Users",
        .id_column      = "id",
        .crud_path      = "/pos/users",
        .cols        = md_pos_users_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

// Required keys first: phone MUST be present and non-empty (values[0]
// drives the SERVE_* 400), then the identity fields the email input
// always send. profile_pic rides the optional block: the master form
// renders it as a file input (COL_TYPE_IMG), and an empty file input is
// ABSENT from the POST - treating it as required turned every no-file
// create/update into a 400. Absent/empty keeps the stored pic (COALESCE
// below) or stores NULL on insert, which is what create_pos_user always
// documented. Optional keys ride body first, query second - the
// /pos/customers and /pos/org child tabs pass their fk in the query
// string; status/location/user_type default when absent (see SQL above).
// Bind order stays phone,first_name,last_name,username,email,profile_pic,
// status,... : the opt block appends in list order, so profile_pic must
// lead it.
SERVE_CREATE(pos_users, pos_user, usr_fields)
SERVE_UPDATE(pos_users, pos_user, usr_fields)
SERVE_SOFT_DELETE(pos_users, pos_user)

// ---- /pos/dictionaries -----------------------------

MD_Columns md_dictionaries_columns = MD_COLS_INIT(
    { .name = "category",   .label = "Category", .flags = COL_TYPE_TEXT },
    { .name = "code",       .label = "Code",     .flags = COL_TYPE_TEXT },
    { .name = "label",      .label = "Label",    .flags = COL_TYPE_TEXT },
    { .name = "sort_order", .label = "Sort",     .flags = COL_TYPE_NUM },
);

// Required keys first: category drives the SERVE_CREATE 400 guard; the
// sort key is optional and defaults to 0 (pos_num: empty -> SQL_I(0)),
// matching the column DEFAULT on both dialects. The macro pastes
// create_ + singular -> create_pos_dict and generates the route handler
// serve_pos_dict_create.

static bool create_pos_dict(db_t *db, String_View *values, size_t count) {
    if (count < dict_fields.count) return false;

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO dictionaries "
                         "(category, code, label, sort_order) "
                         "VALUES (?, ?, ?, ?);",
        [SQL_MYSQL]    =  "INSERT INTO dictionaries "
                         "(category, code, label, sort_order) "
                         "VALUES (?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO dictionaries "
                         "(category, code, label, sort_order) "
                         "VALUES ($1, $2, $3, $4);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&dict_fields.items[0],   values[0]),
        sql_field_val(&dict_fields.items[1],       values[1]),
        sql_field_val(&dict_fields.items[2],      values[2]),
        sql_field_val(&dict_fields.items[3], values[3]));
}
SERVE_CREATE(pos_dict, pos_dict, dict_fields)

// create-only page (create_only): the add form + POST /create; no row
// actions (edit/delete/restore hidden, no such routes registered).
void serve_pos_dict(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "dictionaries",
        .title          = "Dictionaries",
        .id_column      = "id",
        .crud_path      = "/pos/dictionaries",
        .cols        = md_dictionaries_columns,
        .create_only    = 1,
    };
    serve_master_child(sc, &config);
}
