#ifndef POS_STOCK_CSV_H_
#define POS_STOCK_CSV_H_

#include "src/http/serve.h"

/* CSV in/out for /pos/stocks (wiki/finance.md 4.1).
 *
 *   GET  /pos/stocks/export.csv      live stock rows, pinned column set
 *   GET  /pos/stocks/movements.csv   stock_ledger rows, ?from=&to= (YYYY-MM-DD)
 *   POST /pos/stocks/import          one CSV in field `csv` (text or file)
 *
 * All three sit under the /pos/stocks prefix, so auth_gate's route table
 * gates them with SD.STOCK.ADJUST exactly like the page itself - no
 * hardcoded role anywhere.
 *
 * Import contract (4.1 / 4.5):
 *   - header must carry `sku` and `quantity_milli`; `org_unit_id` and
 *     `variant_id` are optional (session org / the single stock row)
 *   - every data line is validated BEFORE anything is written; rejects
 *     are reported with their physical line number and reason (unknown
 *     SKU, no/ambiguous stock row, bad or non-positive quantity,
 *     duplicate org+sku+variant within the file)
 *   - the clean rows then apply in ONE transaction through stock_move()
 *     (the 4.1 funnel: quantity + ledger + lots + alert + journal). If
 *     any apply fails the whole batch rolls back - a mid-batch failure
 *     leaves the database exactly as it was.
 *   - quantities are targets, never clamped: a target must be > 0 and
 *     the funnel refuses a result below zero.
 */

/* Raw toolbar HTML for MD_MasterConfig.toolbar_html on /pos/stocks:
 * export link, movements export (date range), import file form. Written
 * against class tokens that already exist under display/ so tailwind
 * (which only scans ./display) has generated them. */
extern const char *POS_STOCKS_TOOLBAR;

void serve_pos_stocks_export_csv(Serve_Context *sc);
void serve_pos_stocks_movements_csv(Serve_Context *sc);
void serve_pos_stocks_import(Serve_Context *sc);

#endif // !POS_STOCK_CSV_H_
