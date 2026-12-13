#ifndef POS_RECEIVE_H_
#define POS_RECEIVE_H_

#include "src/http/serve.h"

/* GRN receiving (wiki/finance.md 4.2/Stage 7) - DEV ENV ONLY.
 * The routes register only when WEBC_DEV is set (see webc_dev_mode in
 * src/http/serve.c), so production 404s here and the sidebar entry does
 * not exist either.
 *
 * GET  /pos/receive           open purchase orders (APPROVED /
 *                             PARTIAL_RECEIVED) awaiting receipt;
 *                             ?po=<id> shows the per-line receive form.
 * POST /pos/receive/<id>/confirm
 *                             validate every entered quantity first, then
 *                             in ONE transaction: goods_receipt +
 *                             goods_receipt_items, one stock_move_ex per
 *                             line (GRN -> FIFO lot, ledger row), ONE
 *                             consolidated journal (DR 1200 Inventory /
 *                             CR 2020 GRN Unbilled Clearing), PO items
 *                             received_qty_milli and the PO status
 *                             (PARTIAL_RECEIVED / RECEIVED).
 * Gated by SD.STOCK.ADJUST (auth.c perm_rules) - receiving is a stock
 * write, the same permission as /pos/stocks. */
void serve_pos_receive(Serve_Context *sc);
void serve_pos_receive_confirm(Serve_Context *sc);

#endif // !POS_RECEIVE_H_
