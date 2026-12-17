#include "customer_interactions.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"
enum {
    ITC_KIND, ITC_RAW_PAYLOAD, ITC_USER_ID, ITC_CUSTOMER_ID,
    ITC_COUNT
};

static const Sql_Fields itc_fields = SQL_FIELDS_INIT(

    [ITC_KIND]        = { "kind",        SQLF_INT0 },
    [ITC_RAW_PAYLOAD] = { "raw_payload", SQLF_TEXT },
    [ITC_USER_ID]     = { "user_id",     FLD_OPT|SQLF_NULL_EMPTY },
    [ITC_CUSTOMER_ID] = { "customer_id", FLD_OPT|SQLF_NULL_EMPTY },

);

// =========================================================================
// customer_interactions rows: created/edited from the /pos/customers
// Activity child tab (customer_id rides the form's query string).
// user_id is nullable (anonymous touches).
// =========================================================================

static bool create_interaction(db_t *db, String_View *values, size_t count) {
    if (count < itc_fields.count) return false;
    // Generate the id here (not the column default) so the non-SQLite
    // writers can add the customer_interaction_kinds edge row without a
    // second lookup.  SQLite's insert trigger uses the same NEW.id.
    char id[37];
    if (!webc_uuid(id)) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO customer_interactions "
                         "(id, user_id, customer_id, kind, raw_payload) "
                         "VALUES (?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO customer_interactions "
                         "(id, user_id, customer_id, kind, raw_payload) "
                         "VALUES (?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO customer_interactions "
                         "(id, user_id, customer_id, kind, raw_payload) "
                         "VALUES ($1, $2, $3, $4, $5);",
    };
    if (!sql_exec(db, q[db->lang],
        SQL_SV(sv_from_cstr(id)),
        sql_field_val(&itc_fields.items[ITC_USER_ID], values[2]),
        sql_field_val(&itc_fields.items[ITC_CUSTOMER_ID], values[3]),
        sql_field_val(&itc_fields.items[ITC_KIND], values[0]),
        sql_field_val(&itc_fields.items[ITC_RAW_PAYLOAD], values[1]))) {
        return false;
    } 
    if (db->lang != SQL_SQLITE) {
        // SQLite has trg_customer_interactions_edge_insert; the other
        // dialects add the edge row explicitly (repo is trigger-free).
        static const char *const edge[SQL_LANG_COUNT] = {
            [SQL_MYSQL]    = "INSERT IGNORE INTO customer_interaction_kinds "
                             "(interaction_id, kind) VALUES (?, ?);",
            [SQL_POSTGRES] = "INSERT INTO customer_interaction_kinds "
                             "(interaction_id, kind) VALUES ($1, $2) "
                             "ON CONFLICT DO NOTHING;",
        };
        if (!sql_exec(db, edge[db->lang],
            SQL_SV(sv_from_cstr(id)),
            sql_field_val(&itc_fields.items[ITC_KIND], values[0]))) {
            return false;
        }
    }
    return true;
}

static bool update_interaction(db_t *db, String_View *values, size_t count,
                               String_View id)
{
    if (count < itc_fields.count) return false;
    // customer_id is never UPDATEd (the child edit form's query fk just
    // echoes the stored value back).
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE customer_interactions SET "
                         "kind = COALESCE(?, kind), "
                         "raw_payload = COALESCE(NULLIF(?, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE customer_interactions SET "
                         "kind = COALESCE(?, kind), "
                         "raw_payload = COALESCE(NULLIF(?, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE customer_interactions SET "
                         "kind = COALESCE($1, kind), "
                         "raw_payload = COALESCE(NULLIF($2, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF($3, ''), user_id) "
                         "WHERE id = $4;",
    };
    if (!sql_exec(db, q[db->lang],
        sql_null_or_int(values[ITC_KIND]),
        SQL_SV(values[1]),
        sql_null_if_empty(values[2]),
        SQL_SV(id))) {
        return false;
    }
    if (db->lang != SQL_SQLITE) {
        // SQLite has trg_customer_interactions_edge_update; the other
        // dialects resync the edge row from the stored (COALESCEd) kind.
        static const char *const del[SQL_LANG_COUNT] = {
            [SQL_MYSQL]    = "DELETE FROM customer_interaction_kinds "
                             "WHERE interaction_id = ?;",
            [SQL_POSTGRES] = "DELETE FROM customer_interaction_kinds "
                             "WHERE interaction_id = $1;",
        };
        static const char *const add[SQL_LANG_COUNT] = {
            [SQL_MYSQL]    = "INSERT IGNORE INTO customer_interaction_kinds "
                             "(interaction_id, kind) "
                             "SELECT id, kind FROM customer_interactions "
                             "WHERE id = ?;",
            [SQL_POSTGRES] = "INSERT INTO customer_interaction_kinds "
                             "(interaction_id, kind) "
                             "SELECT id, kind FROM customer_interactions "
                             "WHERE id = $1 ON CONFLICT DO NOTHING;",
        };
        if (!sql_exec(db, del[db->lang], SQL_SV(id))) return false;
        if (!sql_exec(db, add[db->lang], SQL_SV(id))) return false;
    }
    return true;
}

static bool soft_delete_interaction(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE customer_interactions "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE customer_interactions SET deleted_at = UTC_TIMESTAMP() "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE customer_interactions SET deleted_at = now() "
                         "WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static bool restore_interaction(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE customer_interactions "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE customer_interactions "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE customer_interactions "
                         "SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

SERVE_CREATE(pos_customer_interactions, interaction, itc_fields)
SERVE_UPDATE(pos_customer_interactions, interaction, itc_fields)
SERVE_SOFT_DELETE(pos_customer_interactions, interaction)
