#include "ledger.h"

#include <stdio.h>
#include <stdlib.h>

#include "third_party/nob/nob.h"
#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/pos/stock_flow.h"
#include "src/http/utils.h"

// =========================================================================
// stock_ledger rows: movement log entries created from the /pos/stocks
// child tab (stock_id rides the form's query string). reference_type is
// the free enum ORDER | PURCHASE | ADJUST | RETURN; note stays on its
// DEFAULT NULL (not a form column).
//
// One write funnel (wiki/finance.md 4.1): the form's qty_change is a
// delta, not a fact - balance_after is computed from the live row and
// the quantity moves with it, so the ledger and inventory_stocks can
// never disagree. created_by (users.id) is NOT NULL - the form carries
// it, empty -> the signed-in user -> the first seeded user. No
// soft-delete: stock_ledger has no deleted_at and never will.
// =========================================================================

static bool create_pos_ledger(db_t *db, String_View *fields, size_t count) {
    if (count < 6) return false;
    // fields: reference_type, reference_id, qty_change_milli,
    //         balance_after_milli (ignored: stock_move computes it),
    //         created_by (opt), stock_id (opt)
    String_View stock_id = fields[5];
    if (stock_id.count == 0) return false;
    long long delta = fields[2].count
        ? atoll(temp_sprintf("%.*s", (int) fields[2].count,
                             fields[2].data)) : 0;
    char err[192] = {0};
    if (!stock_move(db,
                    temp_sprintf("%.*s", (int) stock_id.count, stock_id.data),
                    delta,
                    temp_sprintf("%.*s", (int) fields[0].count, fields[0].data),
                    fields[1].count
                        ? temp_sprintf("%.*s", (int) fields[1].count,
                                       fields[1].data) : NULL,
                    0,
                    fields[4].count
                        ? temp_sprintf("%.*s", (int) fields[4].count,
                                       fields[4].data) : NULL,
                    NULL, NULL, err, sizeof err)) {
        nob_log(NOB_ERROR, "ledger move: %s", err);
        return false;
    }
    return true;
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
