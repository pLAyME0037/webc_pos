#ifndef POS_FINANCE_H_
#define POS_FINANCE_H_

#include "src/layout/master_child.h"

/* /pos/finance: read_only view of journal_entries -- GET route only,
 * no write handlers registered (see route.c). financial_ledgers (the
 * legacy ledger it used to show) is dropped by 0016_finance_core. */
void serve_pos_finance(Serve_Context *sc);

#endif // !POS_FINANCE_H_
