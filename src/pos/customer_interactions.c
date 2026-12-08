#include "customer_interactions.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/http/utils.h"

// =========================================================================
// customer_interactions rows: created/edited from the /pos/customers
// Activity child tab (customer_id rides the form's query string).
// user_id is nullable (anonymous touches).
// =========================================================================

static bool create_interaction(db_t *db, String_View *fields, size_t count) {
    if (count < 4) return false;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))   return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(id)))) return_defer(false);
    if (!sql_bind(&stmt, 2, sql_fgsv(fields[2]))) return_defer(false);  // user
    if (!sql_bind(&stmt, 3, sql_fgsv(fields[3]))) return_defer(false);  // customer
    if (!sql_bind(&stmt, 4, sql_num(fields[0])))  return_defer(false);  // kind
    if (!sql_bind(&stmt, 5, SQL_SV(fields[1])))   return_defer(false);  // payload
    if (!sql_final_step(&stmt))                   return_defer(false);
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
        sql_stmt es = {0};
        bool eok = sql_prepare(db, edge[db->lang], &es)
            && sql_bind(&es, 1, SQL_SV(sv_from_cstr(id)))
            && sql_bind(&es, 2, sql_num(fields[0]))
            && sql_final_step(&es);
        sql_finalize(&es);
        if (!eok) return_defer(false);
    }
defer:
    sql_finalize(&stmt);
    return result;
}

static bool update_interaction(db_t *db, String_View *fields, size_t count,
                               String_View id)
{
    if (count < 4) return false;
    // customer_id is never UPDATEd (the child edit form's query fk just
    // echoes the stored value back).
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE customer_interactions SET "
                         "kind = COALESCE(NULLIF(?, ''), kind), "
                         "raw_payload = COALESCE(NULLIF(?, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE customer_interactions SET "
                         "kind = COALESCE(NULLIF(?, ''), kind), "
                         "raw_payload = COALESCE(NULLIF(?, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF(?, ''), user_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE customer_interactions SET "
                         "kind = COALESCE(NULLIF($1, ''), kind), "
                         "raw_payload = COALESCE(NULLIF($2, ''), raw_payload), "
                         "user_id = COALESCE(NULLIF($3, ''), user_id) "
                         "WHERE id = $4;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))     return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(fields[0])))   return_defer(false);  // kind
    if (!sql_bind(&stmt, 2, SQL_SV(fields[1])))   return_defer(false);  // payload
    if (!sql_bind(&stmt, 3, sql_fgsv(fields[2]))) return_defer(false);  // user
    if (!sql_bind(&stmt, 4, SQL_SV(id)))          return_defer(false);
    if (!sql_final_step(&stmt))                   return_defer(false);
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
        sql_stmt es = {0};
        bool eok = sql_prepare(db, del[db->lang], &es)
            && sql_bind(&es, 1, SQL_SV(id))
            && sql_final_step(&es);
        sql_finalize(&es);
        if (!eok) return_defer(false);
        es = (sql_stmt) {0};
        eok = sql_prepare(db, add[db->lang], &es)
            && sql_bind(&es, 1, SQL_SV(id))
            && sql_final_step(&es);
        sql_finalize(&es);
        if (!eok) return_defer(false);
    }
defer:
    sql_finalize(&stmt);
    return result;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(id)))      return_defer(false);
    if (!sql_final_step(&stmt))               return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(id)))      return_defer(false);
    if (!sql_final_step(&stmt))               return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

static const char *itc_fields[] = { "kind", "raw_payload" };
static const char *itc_opt_fields[] = { "user_id", "customer_id" };
SERVE_CREATE(pos_customer_interactions, interaction, itc_fields, itc_opt_fields)
SERVE_UPDATE(pos_customer_interactions, interaction, itc_fields, itc_opt_fields)
SERVE_SOFT_DELETE(pos_customer_interactions, interaction)
