#ifndef POS_JOURNAL_H_
#define POS_JOURNAL_H_

#include "src/db/db.h"

/* Double-entry posting for 0016_finance_core (wiki/finance.md section 3).
 * The sqlite3 dialect carries the integrity triggers; mysql splits scripts
 * too naively for trigger bodies and postgres is a spec-only stub, so the
 * same rules are enforced here in C before/inside the caller's
 * transaction (trg_je_validate_before_post mirror):
 *   - at least 2 lines, every account postable and active
 *   - debits == credits and > 0, summed over base_amount_khr
 *   - the fiscal period covering entry_date must exist and be OPEN
 *   - the header starts DRAFT (trg_je_prevent_insert_posted), the lines
 *     go in, then status flips to POSTED with posted_by/posted_at
 * All of it runs inside the caller's open transaction, so a violation
 * aborts the whole business event (a sale that cannot post its journal
 * must not leave an order behind). */
typedef struct {
    const char *account_id;   /* chart_of_accounts.id (postable+active) */
    int         is_debit;     /* 1 = DEBIT, 0 = CREDIT */
    const char *currency;     /* "KHR" / "USD" - minor units of `currency` */
    long long   amount_minor;
    long long   fx_rate_x100; /* KHR*100 per 1 major unit (KHR = 100) */
    long long   base_amount_khr;
} Journal_Line;

typedef enum {
    JOURNAL_OK = 0,     /* entry inserted as DRAFT and posted */
    JOURNAL_NO_PERIOD,  /* no fiscal period covers entry_date: nothing was
                         * written (caller logs and decides - a missing
                         * period is a configuration gap, not a violation) */
    JOURNAL_VIOLATION,  /* a posting rule failed: caller must roll back */
} Journal_Result;

/* Posts one balanced journal entry (header + lines + POSTED flip) inside
 * the caller's transaction. entry_date is YYYY-MM-DD; source_type must be
 * one of the journal_entries CHECK values ('POS_SALE', ...); source_id may
 * be NULL. entry_no is allocated as JE-YYYY-NNNN from the current maximum
 * for that year. On JOURNAL_VIOLATION `err` carries the rule that failed. */
Journal_Result journal_post(db_t *db,
                            const char *org_unit_id,
                            const char *entry_date,
                            const char *source_type,
                            const char *source_id, /* nullable */
                            const char *description,
                            const char *user_id,   /* created_by + posted_by */
                            const Journal_Line *lines,
                            size_t line_count,
                            char *err, size_t err_sz);

#endif // !POS_JOURNAL_H_
