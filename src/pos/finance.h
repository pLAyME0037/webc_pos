#ifndef POS_FINANCE_H_
#define POS_FINANCE_H_

#include "src/layout/master_child.h"

/* /pos/finance: read_only view of journal_entries (no create/edit/delete
 * routes). financial_ledgers (the legacy ledger it used to show) is
 * dropped by 0016_finance_core.
 * Stage 5: /pos/finance/periods lists fiscal_periods with a lock
 * button; POST /pos/finance/periods/<id>/lock locks one (gated
 * SD.FINANCE via the /pos/finance prefix rule in auth.c). */
void serve_pos_finance(Serve_Context *sc);
void serve_pos_finance_periods(Serve_Context *sc);
void serve_pos_finance_lock(Serve_Context *sc);

#endif // !POS_FINANCE_H_
