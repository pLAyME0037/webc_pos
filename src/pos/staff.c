#include "staff.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/shifts.h"
#include "src/http/utils.h"

static const Sql_Fields stf_fields = SQL_FIELDS_INIT(
    { "staff_code", SQLF_TEXT },
    { "user_id", FLD_OPT|SQLF_NULL_EMPTY },
    { "org_unit_id", FLD_OPT|SQLF_NULL_EMPTY },
    { "staff_type_dict_id", FLD_OPT|SQLF_NULL_EMPTY },
    { "hire_date", FLD_OPT|SQLF_NULL_EMPTY },
    { "salary", FLD_OPT|SQLF_NULL_EMPTY },
);

MD_Columns md_staff_columns = MD_COLS_INIT(
    { .name = "staff_code", .label = "Code", .flags = COL_TYPE_TEXT },
    {
        .label        = "Name",
        .flags        = COL_TYPE_COMPOSITE | MD_COL_COMPUTED | MD_COL_NULLABLE,
        .style        = "stack",
        .subcols      = (MD_Column[]) {
            {
                .name      = "name",
                .label     = "Name",
                .flags = COL_TYPE_TEXT,
                .read_sql  = "(SELECT u.name FROM users u "
                             "WHERE u.id = staff.user_id)",
            },
        },
        .subcol_count = 1,
    },
    { .name = "user_id", .label = "User", .flags = COL_TYPE_FK_SELECT,
      .fk_table = "users", .fk_label = "name" },
    { .name = "org_unit_id", .label = "Org", .flags = COL_TYPE_INPUT_SELECT,
      .fk_table = "org_units", .fk_label = "ou_name" },
    { .name = "staff_type_dict_id", .label = "Role", .flags = COL_TYPE_FK_SELECT | MD_COL_NULLABLE,
      .fk_table = "dictionaries", .fk_label = "label",
      .fk_where = "category = 'STAFF_TYPE'" },
    { .name = "hire_date", .label = "Hired", .flags = COL_TYPE_DATE | MD_COL_NULLABLE },
    { .name = "salary", .label = "Salary", .flags = COL_TYPE_NUM | MD_COL_NULLABLE },
);

// DB mutations only -- list loading lives in the master_child engine.
// Column order: (user_id, org_unit_id, staff_code, staff_type_dict_id,
// hire_date, salary).
static bool create_staff_member(db_t *db, String_View *values, size_t count) {
    if (count < stf_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO staff "
                         "(user_id, org_unit_id, staff_code, "
                          "staff_type_dict_id, hire_date, salary) "
                         "VALUES (?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO staff "
                         "(user_id, org_unit_id, staff_code, "
                          "staff_type_dict_id, hire_date, salary) "
                         "VALUES (?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO staff "
                         "(user_id, org_unit_id, staff_code, "
                          "staff_type_dict_id, hire_date, salary) "
                         "VALUES ($1, $2, $3, $4, $5, $6);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&stf_fields.items[1], values[1]),
        sql_field_val(&stf_fields.items[2], values[2]),
        sql_field_val(&stf_fields.items[0], values[0]),
        sql_field_val(&stf_fields.items[3], values[3]),
        sql_field_val(&stf_fields.items[4], values[4]),
        sql_field_val(&stf_fields.items[5], values[5]));
}

static bool update_staff_member(db_t *db, String_View *values, size_t count,
                                String_View id)
{
    if (count < stf_fields.count) return false;
    // Every set is COALESCE: fields missing from a view's body (type,
    // hire_date, salary) keep their stored values; the two fk opts come
    // from body (master) or query (child) -- both carry the same value.
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE staff SET "
                         "staff_code = COALESCE(NULLIF(?, ''), staff_code), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id), "
                         "staff_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "staff_type_dict_id), "
                         "hire_date = COALESCE(NULLIF(?, ''), hire_date), "
                         "salary = COALESCE(?, salary) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE staff SET "
                         "staff_code = COALESCE(NULLIF(?, ''), staff_code), "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id), "
                         "staff_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "staff_type_dict_id), "
                         "hire_date = COALESCE(NULLIF(?, ''), hire_date), "
                         "salary = COALESCE(?, salary) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE staff SET "
                         "staff_code = COALESCE(NULLIF($1, ''), staff_code), "
                         "org_unit_id = COALESCE(NULLIF($2, ''), org_unit_id), "
                         "user_id = COALESCE(NULLIF($3, ''), user_id), "
                         "staff_type_dict_id = COALESCE(NULLIF($4, ''), "
                         "staff_type_dict_id), "
                         "hire_date = COALESCE(NULLIF($5, ''), hire_date), "
                         "salary = COALESCE($6, salary) "
                         "WHERE id = $7;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        sql_null_if_empty(values[2]),
        sql_null_if_empty(values[1]),
        sql_null_if_empty(values[3]),
        sql_null_if_empty(values[4]),
        sql_null_if_empty(values[5]),
        SQL_SV(id));
}

static bool soft_delete_staff_member(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE staff "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE staff SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE staff SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_staff_member(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE staff SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE staff SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE staff SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_staff(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "pos_shifts",
            .title        = "Shifts",
            .fk_column    = "staff_id",
            .id_column    = "id",
            .crud_path    = "/pos/shifts",
            .cols      = md_shifts_child_columns,
            // pos_shifts has no deleted_at (financial history).
            .soft_delete  = 0,
            .no_delete    = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "staff",
        .title          = "Staff",
        .id_column      = "id",
        .crud_path      = "/pos/staff",
        .cols        = md_staff_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

// body keys first (present in all three views), query-driven fks after.
// No name/phone/village keys: person data lives on the linked users row
// (computed Name column reads it), employment facts only here.
SERVE_CREATE(pos_staff, staff_member, stf_fields)
SERVE_UPDATE(pos_staff, staff_member, stf_fields)
SERVE_SOFT_DELETE(pos_staff, staff_member)
