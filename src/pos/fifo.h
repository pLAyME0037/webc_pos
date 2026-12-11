#ifndef POS_FIFO_H_
#define POS_FIFO_H_

#include "src/db/db.h"

/* FIFO cost-lot consumption for 0016_finance_core (stock_cost_lots +
 * stock_lot_allocations, wiki/finance.md section 3). Lots are pooled per
 * org+product exactly like inventory_stocks (a sale line is one product
 * regardless of variant), ordered by received_at then id. A line goes FIFO
 * only when its lots fully cover the quantity - otherwise the caller keeps
 * the legacy products.cost_price_minor figure and leaves the lots alone,
 * which is what every pre-0016 sale does.
 * Consumption runs inside the caller's transaction: each take decrements
 * qty_remaining_milli and returns the segments so the caller can link
 * stock_lot_allocations to the stock_ledger row it just wrote (the ledger
 * is append-only, so the cost must be known before the insert). */

#define FIFO_MAX_SEGMENTS 64

typedef struct {
    char        lot_id[40];
    long long   qty_milli;        // consumed from this lot
    long long   unit_cost_khr;    // per whole unit, frozen on the lot
    long long   total_cost_khr;   // qty x unit, rounded to whole riels
} Fifo_Segment;

/* Total qty_remaining_milli across the org's lots for `product`. */
long long fifo_available_milli(db_t *db, const char *org_unit_id,
                               const char *product_id);

/* Consumes up to need_milli in FIFO order, decrements each lot used and
 * fills segs[0..*n_segs). Returns the KHR cost consumed, or -1 (with `err`
 * set) when the lots do not cover need_milli or on a SQL failure - the
 * caller aborts the transaction either way. Only call after
 * fifo_available_milli() confirmed coverage for the full line. */
long long fifo_take(db_t *db, const char *org_unit_id, const char *product_id,
                    long long need_milli,
                    Fifo_Segment *segs, size_t *n_segs,
                    char *err, size_t err_sz);

#endif // !POS_FIFO_H_
