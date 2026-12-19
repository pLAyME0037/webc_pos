#ifndef POS_STOCK_FLOW_H_
#define POS_STOCK_FLOW_H_

#include "src/db/db.h"

/* One write funnel for every manual stock movement (wiki/finance.md 4.1):
 * quantity change + stock_ledger row + FIFO lot mutation + low-stock alert
 * + journal (when money moved) happen together, inside the caller's open
 * transaction (SERVE_CREATE/UPDATE open it), so ledger and quantity can
 * never disagree. The POS sale and shop checkout keep their own inline
 * walk (they move several stock rows per line and pick costs per row),
 * but they obey the same rules: append-only ledger, lots before the row,
 * journal before commit.
 *
 * Rules enforced here:
 *   - the resulting quantity must never go below zero
 *   - a negative delta on the ledger form must carry reason SHRINKAGE
 *     (the caller checks ref_type; the master edit is the gated
 *     SD.STOCK.ADJUST adjustment and posts ADJUST)
 *   - balance_after is computed from the live row, never trusted from
 *     the form
 *   - a positive delta with unit_cost_khr > 0 creates a FIFO cost lot;
 *     a negative delta consumes lots FIFO when they cover it, else falls
 *     back to products.cost_price_minor (same rule as a sale line)
 *   - crossing min_threshold_milli downwards raises one LOW_STOCK alert
 *   - money moved (cost != 0) posts a balanced journal entry:
 *     outbound DR 6510 Shrinkage / CR 1200 Inventory (source
 *     STOCK_SHRINKAGE or INVENTORY_ADJUST by reason), inbound with cost
 *     DR 1200 / CR 2020 GRN Unbilled Clearing. No fiscal period covering
 *     today logs a warning and skips; a posting-rule violation fails the
 *     move (caller rolls back). */

typedef struct {
    char      ledger_id[40];    /* stock_ledger row written ("" if delta 0) */
    long long balance_after;    /* quantity after the move */
    long long cost_khr;         /* signed: + stock in, - stock out */
    int       low_stock_alert;  /* 1 when a crossing alert was raised */
} Stock_Move_Result;

/* Moves delta_milli (1000 = 1 unit) on `stock_id`. `ref_id`, `created_by`
 * and `note` may be NULL: `created_by` falls back to the signed-in user,
 * then the first seeded users row (stock_ledger.created_by is NOT NULL).
 * Returns false with `err` set on any rule violation or SQL failure; the
 * caller's transaction must then roll back. */
bool stock_move(db_t *db, const char *stock_id, long long delta_milli,
                const char *ref_type, const char *ref_id,
                long long unit_cost_khr, const char *created_by,
                const char *note, Stock_Move_Result *out,
                char *err, size_t err_sz);

/* Same as stock_move, plus `skip_journal`: when true the step-8 journal
 * is NOT posted, so a multi-line business event (a goods receipt) can
 * move each line through the funnel and then post ONE consolidated
 * balanced entry itself instead of one per line. Quantity, ledger, lots
 * and the threshold alert are unaffected. */
bool stock_move_ex(db_t *db, const char *stock_id, long long delta_milli,
                   const char *ref_type, const char *ref_id,
                   long long unit_cost_khr, const char *created_by,
                   const char *note, bool skip_journal,
                   Stock_Move_Result *out,
                   char *err, size_t err_sz);

/* Same as stock_move, but writes the stock_ledger row under the caller's
 * pre-generated UUID (SERVE_CREATE's audit id) instead of minting one. */
bool stock_move_with_id(db_t *db, const char *ledger_id,
                        const char *stock_id, long long delta_milli,
                        const char *ref_type, const char *ref_id,
                        long long unit_cost_khr, const char *created_by,
                        const char *note, Stock_Move_Result *out,
                        char *err, size_t err_sz);

#endif // !POS_STOCK_FLOW_H_
