#include "ledger.h"

#include <stdio.h>
#include <stdlib.h>

#include "third_party/nob/nob.h"
#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/stock_flow.h"
#include "src/http/utils.h"

static const Sql_Fields ldg_fields = SQL_FIELDS_INIT(
    { "reference_type", SQLF_TEXT },
    { "reference_id", SQLF_TEXT },
    { "qty_change_milli", SQLF_TEXT },
    { "balance_after_milli", SQLF_TEXT },
    { "created_by", FLD_OPT },
    { "stock_id", FLD_OPT },
);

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

static bool create_pos_ledger(db_t *db, const char *id,
                              String_View *values, size_t count)
{
    if (count < ldg_fields.count) return false;
    String_View stock_id = values[5];
    if (stock_id.count == 0) return false;
    long long delta = 0;
    if (values[2].count != 0) {
        delta = atoll(temp_sprintf("%.*s", (int) values[2].count, values[2].data));
    }
    const char *ref_id = NULL;
    if (values[1].count != 0) {
        ref_id = temp_sprintf("%.*s", (int) values[1].count, values[1].data);
    }
    const char *created_by = NULL;
    if (values[4].count != 0) {
        created_by = temp_sprintf("%.*s", (int) values[4].count, values[4].data);
    }
    Stock_Move_Result res = {0};
    char err[192] = {0};
    if (!stock_move_with_id(db, id,
                    temp_sprintf("%.*s", (int) stock_id.count, stock_id.data),
                    delta,
                    temp_sprintf("%.*s", (int) values[0].count, values[0].data),
                    ref_id, 0, created_by, NULL, &res, err, sizeof err)) {
        nob_log(NOB_ERROR, "ledger move: %s", err);
        return false;
    }
    return true;
}

// Append-only: no soft_delete/restore (stock_ledger has no deleted_at).

SERVE_CREATE(pos_ledger, pos_ledger, ldg_fields)

