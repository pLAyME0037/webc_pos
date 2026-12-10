#include "ledger.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/http/utils.h"

// =========================================================================
// stock_ledger rows: movement log entries created from the /pos/stocks
// child tab (stock_id rides the form's query string). reference_type is
// the free enum ORDER | PURCHASE | ADJUST | RETURN; note stays on its
// DEFAULT NULL (not a form column).
//
// Phase 1: append-only history. Quantities are milli-units (1000 = 1),
// money is integer KHR, created_by (users.id) is NOT NULL - the form
// carries it, empty -> the first seeded user (same deterministic
// fallback the shop checkout uses for its org/staff). No soft-delete:
// stock_ledger has no deleted_at and never will.
// =========================================================================

static bool create_pos_ledger(db_t *db, String_View *fields, size_t count) {
    if (count < 6) return false;
    // fields: reference_type, reference_id, qty_change_milli,
    //         balance_after_milli, created_by (opt), stock_id (opt)
    String_View created_by = fields[4];
    char fallback[64];
    if (created_by.count == 0) {
        // Copy the id out before finalize: sqlite column text dies with
        // the statement, and a dangling bind would fail the users FK.
        sql_stmt st = {0};
        if (sql_prepare(db,
                "SELECT id FROM users ORDER BY id LIMIT 1;", &st)
            && sql_step(&st) == SQL_ROW
            && sql_col_text(&st, 0)) {
            snprintf(fallback, sizeof fallback, "%s",
                     sql_col_text(&st, 0));
            created_by = sv_from_cstr(fallback);
        }
        sql_finalize(&st);
        if (created_by.count == 0) return false;
    }
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO stock_ledger "
                         "(stock_id, reference_type, reference_id, "
                          "qty_change_milli, balance_after_milli, "
                          "created_by) "
                         "VALUES (?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO stock_ledger "
                         "(stock_id, reference_type, reference_id, "
                          "qty_change_milli, balance_after_milli, "
                          "created_by) "
                         "VALUES (?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO stock_ledger "
                         "(stock_id, reference_type, reference_id, "
                          "qty_change_milli, balance_after_milli, "
                          "created_by) "
                         "VALUES ($1, $2, $3, $4, $5, $6);",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))      return_defer(false);
    if (!sql_bind(&stmt, 1, sql_fgsv(fields[5])))  return_defer(false);  // stock
    if (!sql_bind(&stmt, 2, SQL_SV(fields[0])))    return_defer(false);  // type
    if (!sql_bind(&stmt, 3, sql_fgsv(fields[1])))  return_defer(false);  // ref id
    if (!sql_bind(&stmt, 4, sql_num(fields[2])))   return_defer(false);  // change
    if (!sql_bind(&stmt, 5, sql_num(fields[3])))   return_defer(false);  // balance
    if (!sql_bind(&stmt, 6, SQL_SV(created_by)))   return_defer(false);  // user
    if (!sql_final_step(&stmt))                    return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

// stock_id is never UPDATEd (a log entry belongs to its stock row);
// created_by stays too (the doer of record never changes).
static bool update_pos_ledger(db_t *db, String_View *fields, size_t count,
                              String_View id)
{
    if (count < 6) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE stock_ledger SET "
                         "reference_type = COALESCE(NULLIF(?, ''), reference_type), "
                         "reference_id = COALESCE(NULLIF(?, ''), reference_id), "
                         "qty_change_milli = COALESCE(NULLIF(?, ''), "
                         "qty_change_milli), "
                         "balance_after_milli = COALESCE(NULLIF(?, ''), "
                         "balance_after_milli) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE stock_ledger SET "
                         "reference_type = COALESCE(NULLIF(?, ''), reference_type), "
                         "reference_id = COALESCE(NULLIF(?, ''), reference_id), "
                         "qty_change_milli = COALESCE(NULLIF(?, ''), "
                         "qty_change_milli), "
                         "balance_after_milli = COALESCE(NULLIF(?, ''), "
                         "balance_after_milli) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE stock_ledger SET "
                         "reference_type = COALESCE(NULLIF($1, ''), reference_type), "
                         "reference_id = COALESCE(NULLIF($2, ''), reference_id), "
                         "qty_change_milli = COALESCE(NULLIF($3, ''), "
                         "qty_change_milli), "
                         "balance_after_milli = COALESCE(NULLIF($4, ''), "
                         "balance_after_milli) "
                         "WHERE id = $5;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    for (int i = 1; i <= 4; ++i) {
        if (!sql_bind(&stmt, i, SQL_SV(fields[i - 1]))) return_defer(false);
    }
    if (!sql_bind(&stmt, 5, SQL_SV(id))) return_defer(false);
    if (!sql_final_step(&stmt))          return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

// Append-only: no soft_delete/restore (stock_ledger has no deleted_at).

static const char *ldg_fields[] = {
    "reference_type", "reference_id", "qty_change_milli",
    "balance_after_milli",
};
static const char *ldg_opt_fields[] = { "created_by", "stock_id" };
SERVE_CREATE(pos_ledger, pos_ledger, ldg_fields, ldg_opt_fields)
SERVE_UPDATE(pos_ledger, pos_ledger, ldg_fields, ldg_opt_fields)
