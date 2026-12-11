#include "fifo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "third_party/nob/nob.h"

// =========================================================================
// FIFO cost lots: read the org's lots for one product in received order,
// consume them, and report the exact KHR cost so the caller can write
// stock_ledger + stock_lot_allocations + order_items.cogs_khr from the
// same numbers (wiki/finance.md section 3).
// =========================================================================

static const char *const avail_q[SQL_LANG_COUNT] = {
    [SQL_SQLITE]   = "SELECT COALESCE(SUM(qty_remaining_milli), 0) "
                     "FROM stock_cost_lots "
                     "WHERE org_unit_id = ? AND product_id = ?;",
    [SQL_MYSQL]    = "SELECT COALESCE(SUM(qty_remaining_milli), 0) "
                     "FROM stock_cost_lots "
                     "WHERE org_unit_id = ? AND product_id = ?;",
    [SQL_POSTGRES] = "SELECT COALESCE(SUM(qty_remaining_milli), 0) "
                     "FROM stock_cost_lots "
                     "WHERE org_unit_id = $1 AND product_id = $2;",
};

// FIFO order: oldest receipt first, id as the deterministic tie-break
// (seeded/test lots share a received_at down to the millisecond).
static const char *const lots_q[SQL_LANG_COUNT] = {
    [SQL_SQLITE]   = "SELECT id, qty_remaining_milli, unit_cost_khr "
                     "FROM stock_cost_lots "
                     "WHERE org_unit_id = ? AND product_id = ? "
                     "  AND qty_remaining_milli > 0 "
                     "ORDER BY received_at ASC, id ASC;",
    [SQL_MYSQL]    = "SELECT id, qty_remaining_milli, unit_cost_khr "
                     "FROM stock_cost_lots "
                     "WHERE org_unit_id = ? AND product_id = ? "
                     "  AND qty_remaining_milli > 0 "
                     "ORDER BY received_at ASC, id ASC;",
    [SQL_POSTGRES] = "SELECT id, qty_remaining_milli, unit_cost_khr "
                     "FROM stock_cost_lots "
                     "WHERE org_unit_id = $1 AND product_id = $2 "
                     "  AND qty_remaining_milli > 0 "
                     "ORDER BY received_at ASC, id ASC;",
};

static const char *const dec_q[SQL_LANG_COUNT] = {
    [SQL_SQLITE]   = "UPDATE stock_cost_lots "
                     "SET qty_remaining_milli = qty_remaining_milli - ? "
                     "WHERE id = ? AND qty_remaining_milli >= ?;",
    [SQL_MYSQL]    = "UPDATE stock_cost_lots "
                     "SET qty_remaining_milli = qty_remaining_milli - ? "
                     "WHERE id = ? AND qty_remaining_milli >= ?;",
    [SQL_POSTGRES] = "UPDATE stock_cost_lots "
                     "SET qty_remaining_milli = qty_remaining_milli - $1 "
                     "WHERE id = $2 AND qty_remaining_milli >= $3;",
};

long long fifo_available_milli(db_t *db, const char *org_unit_id,
                               const char *product_id)
{
    long long total = 0;
    sql_stmt st = {0};
    if (sql_prepare(db, avail_q[db->lang], &st)
        && sql_bind(&st, 1, SQL_SV(sv_from_cstr(org_unit_id)))
        && sql_bind(&st, 2, SQL_SV(sv_from_cstr(product_id)))
        && sql_step(&st) == SQL_ROW) {
        const char *v = sql_col_text(&st, 0);
        total = v ? atoll(v) : 0;
    }
    sql_finalize(&st);
    return total;
}

long long fifo_take(db_t *db, const char *org_unit_id, const char *product_id,
                    long long need_milli,
                    Fifo_Segment *segs, size_t *n_segs,
                    char *err, size_t err_sz)
{
    if (!db || !org_unit_id || !product_id || !segs || !n_segs
        || need_milli <= 0) {
        if (err && err_sz) snprintf(err, err_sz, "fifo_take: bad arguments");
        return -1;
    }
    *n_segs = 0;

    // Read the lot walk first (oldest first), then mutate: an open SELECT
    // must not sit on the same connection while the updates run.
    typedef struct { char id[40]; long long rem, unit; } Lot;
    Lot lots[FIFO_MAX_SEGMENTS];
    size_t n_lots = 0;
    {
        Sql_Step rc = SQL_DONE;
        sql_stmt st = {0};
        if (!sql_prepare(db, lots_q[db->lang], &st)
            || !sql_bind(&st, 1, SQL_SV(sv_from_cstr(org_unit_id)))
            || !sql_bind(&st, 2, SQL_SV(sv_from_cstr(product_id)))) {
            sql_finalize(&st);
            if (err && err_sz)
                snprintf(err, err_sz, "fifo_take: could not read cost lots");
            return -1;
        }
        while (n_lots < FIFO_MAX_SEGMENTS
               && (rc = sql_step(&st)) == SQL_ROW) {
            const char *id = sql_col_text(&st, 0);
            const char *rem = sql_col_text(&st, 1);
            const char *unit = sql_col_text(&st, 2);
            if (!id) continue;
            snprintf(lots[n_lots].id, sizeof lots[n_lots].id, "%s", id);
            lots[n_lots].rem = rem ? atoll(rem) : 0;
            lots[n_lots].unit = unit ? atoll(unit) : 0;
            ++n_lots;
        }
        sql_finalize(&st);
        if (rc == SQL_ERROR) {
            if (err && err_sz)
                snprintf(err, err_sz, "fifo_take: could not read cost lots");
            return -1;
        }
    }

    long long left = need_milli, cost = 0;
    size_t li = 0;
    while (left > 0 && li < n_lots) {
        long long take = lots[li].rem < left ? lots[li].rem : left;
        if (take <= 0) { ++li; continue; }
        if (*n_segs >= FIFO_MAX_SEGMENTS) {
            if (err && err_sz)
                snprintf(err, err_sz, "fifo_take: too many cost lots");
            return -1;
        }
        Fifo_Segment *sg = &segs[*n_segs];
        snprintf(sg->lot_id, sizeof sg->lot_id, "%s", lots[li].id);
        sg->qty_milli = take;
        sg->unit_cost_khr = lots[li].unit;
        sg->total_cost_khr = (lots[li].unit * take + 500) / 1000;
        ++*n_segs;
        cost += sg->total_cost_khr;

        char take_s[24];
        snprintf(take_s, sizeof take_s, "%lld", take);
        sql_stmt st = {0};
        bool ok = sql_prepare(db, dec_q[db->lang], &st)
               && sql_bind(&st, 1, SQL_SV(sv_from_cstr(take_s)))
               && sql_bind(&st, 2, SQL_SV(sv_from_cstr(lots[li].id)))
               && sql_bind(&st, 3, SQL_SV(sv_from_cstr(take_s)))
               && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            if (err && err_sz)
                snprintf(err, err_sz, "fifo_take: could not decrement a lot");
            return -1;
        }
        lots[li].rem -= take;
        left -= take;
        if (lots[li].rem <= 0) ++li;
    }
    if (left > 0) {
        // Coverage was checked before the line started; hitting this means
        // a concurrent writer touched the lots - abort the transaction.
        if (err && err_sz)
            snprintf(err, err_sz, "fifo_take: cost lots do not cover the line");
        return -1;
    }
    return cost;
}
