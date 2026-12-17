#include "customers.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/pos/pos.h"     // md_pos_users_columns (users child tab)
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields cst_fields = SQL_FIELDS_INIT(
    { "customer_type_dict_id", SQLF_TEXT },
    { "loyalty_points",        SQLF_INT0 },
);

// DB mutations only -- list loading lives in the master_child engine.
static bool create_customer(db_t *db, String_View *values, size_t count) {
    if (count < cst_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO customers "
                         "(customer_type_dict_id, loyalty_points) "
                         "VALUES (?, ?);",
        [SQL_MYSQL]    = "INSERT INTO customers "
                         "(customer_type_dict_id, loyalty_points) "
                         "VALUES (?, ?);",
        [SQL_POSTGRES] = "INSERT INTO customers "
                         "(customer_type_dict_id, loyalty_points) "
                         "VALUES ($1, $2);",
    };
    return sql_exec_fields(db, q[db->lang], &cst_fields, values, count);
}

static bool update_customer(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < cst_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE customers SET "
                         "customer_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "customer_type_dict_id), "
                         "loyalty_points = COALESCE(?, loyalty_points) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE customers SET "
                         "customer_type_dict_id = COALESCE(NULLIF(?, ''), "
                         "customer_type_dict_id), "
                         "loyalty_points = COALESCE(?, loyalty_points) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE customers SET "
                         "customer_type_dict_id = COALESCE(NULLIF($1, ''), "
                         "customer_type_dict_id), "
                         "loyalty_points = COALESCE($2, loyalty_points) "
                         "WHERE id = $3;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]), sql_null_or_int(values[1]), SQL_SV(id));
}

static bool soft_delete_customer(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE customers "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE customers SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE customers SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static bool restore_customer(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE customers SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE customers SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE customers SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

MD_Columns md_customers_columns = MD_COLS_INIT(
    { .name = "customer_type_dict_id", .label = "Tier",
      .flags = COL_TYPE_FK_SELECT, 
      .fk_table = "dictionaries", .fk_label = "label",
      .fk_where = "category = 'CUSTOMER_TYPE'" },
    { .name = "loyalty_points", .label = "Points", .flags = COL_TYPE_NUM },
    { .name = "created_at", .label = "Since", .flags = COL_TYPE_DATE | MD_COL_COMPUTED },
);

void serve_pos_customers(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "users",
            .title        = "Users",
            .fk_column    = "customer_id",
            .id_column    = "id",
            .crud_path    = "/pos/users",
            .cols         = md_pos_users_columns,
            .soft_delete  = 1,
        }, {
            .table        = "customer_interactions",
            .title        = "Activity",
            .fk_column    = "customer_id",
            .id_column    = "id",
            .crud_path    = "/pos/customer_interactions",
            .cols         = MD_COLS(
                MD_FK("user_id", "User", "users", "name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
                MD_STACK("Event",
                    MD_FK("kind", "Kind", "interaction_kind_dicts", "label", COL_TYPE_FK_SELECT),
                    MD_FIELD("raw_payload", "Payload", COL_TYPE_TEXT)
                    ),
                // 0015 blame: anonymous storefront rows carry the webc_vid device id
                // and the source that wrote them (STORE/POS/...); flags holds the
                // EDITED/PINNED/SYSTEM/PRIVATE bits (0014).
                MD_FIELD("visitor_id", "Visitor", COL_TYPE_TEXT | MD_COL_NULLABLE),
                MD_FIELD("source", "Source", COL_TYPE_TEXT),
                MD_FIELD("flags", "Flags", COL_TYPE_NUM)),
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "customers",
        .title          = "Customers",
        .id_column      = "id",
        .crud_path      = "/pos/customers",
        .cols           = md_customers_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_customers, customer, cst_fields)
SERVE_UPDATE(pos_customers, customer, cst_fields)
SERVE_SOFT_DELETE(pos_customers, customer)
