#ifndef POS_STOCK_CSV_H_
#define POS_STOCK_CSV_H_

#include "src/http/serve.h"

/* CSV in/out for /pos/stocks (wiki/finance.md 4.1 + 0019 provenance).
 *
 *   GET  /pos/stocks/export.csv      live stock rows, pinned column set
 *   GET  /pos/stocks/movements.csv   stock_ledger rows, ?from=&to= (YYYY-MM-DD)
 *   POST /pos/stocks/import          MAKER step: validate + stage a batch
 *   GET  /pos/stocks/import?batch=   validation preview (counts + rejects)
 *   POST /pos/stocks/import/apply    CHECKER step: approve + apply (SoD)
 *   POST /pos/stocks/import/reject   CHECKER step: decline the batch
 *   GET  /pos/stocks/import/receipt  signed receipt (print-first HTML)
 *   GET  /pos/stocks/provenance      audit trail: export_logs + batches
 *
 * All sit under the /pos/stocks prefix, so auth_guarded_uri +
 * the /pos/stocks -> SD.STOCK.ADJUST page gate cover them exactly like
 * the page itself - no hardcoded role anywhere.
 *
 * Import contract (4.1 / 4.5 + migration 0019):
 *   - header must carry `sku` and `quantity_milli`; `org_unit_id` and
 *     `variant_id` are optional (session org / the single stock row)
 *   - every data line is validated BEFORE anything is written; rejects
 *     are reported with their physical line number and reason (unknown
 *     SKU, no/ambiguous stock row, bad or non-positive quantity,
 *     duplicate org+sku+variant within the file)
 *   - staging freezes the payload (file_text + SHA-256 + reject report)
 *     into import_batches and redirects to the preview - NOTHING moves
 *   - only a SECOND user (maker <> checker, enforced atomically in the
 *     UPDATE's WHERE clause) can approve; the approve transaction flips
 *     pending -> applied FIRST, then applies the clean rows through
 *     stock_move() in ONE transaction (the 4.1 funnel: quantity + ledger
 *     + lots + alert + journal). Any failure rolls the WHOLE thing back,
 *     including the status flip - the batch stays pending and retryable.
 *     The approve path re-validates the STORED payload in the maker's
 *     staging context, so the file that applies is byte-identical to the
 *     file that was staged (file_sha256 proves it).
 *   - quantities are targets, never clamped: a target must be > 0 and
 *     the funnel refuses a result below zero.
 *   - every export appends an immutable export_logs row (payload SHA-256,
 *     row count, user, timestamp); the rows are never updated.
 */

/* Raw toolbar HTML for MD_MasterConfig.toolbar_html on /pos/stocks:
 * export link, movements export (date range), import file form, audit
 * trail link. Written against class tokens that already exist under
 * display/ so tailwind (which only scans ./display) has generated them. */
extern const char *POS_STOCKS_TOOLBAR;

void serve_pos_stocks_export_csv(Serve_Context *sc);
void serve_pos_stocks_movements_csv(Serve_Context *sc);
void serve_pos_stocks_import(Serve_Context *sc);
void serve_pos_stocks_import_batch(Serve_Context *sc);
void serve_pos_stocks_import_apply(Serve_Context *sc);
void serve_pos_stocks_import_reject(Serve_Context *sc);
void serve_pos_stocks_import_receipt(Serve_Context *sc);
void serve_pos_stocks_provenance(Serve_Context *sc);

#endif // !POS_STOCK_CSV_H
