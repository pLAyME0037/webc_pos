#include "journal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "third_party/nob/nob.h"
#include "src/http/utils.h"

// =========================================================================
// journal_post: balance + fiscal-period + account checks, then the
// DRAFT -> lines -> POSTED sequence from wiki/finance.md section 3, all in
// the caller's transaction. Mirrors trg_je_validate_before_post so the
// dialects without triggers (mysql, postgres) enforce the same rules.
// =========================================================================

static void jerr(char *err, size_t err_sz, const char *msg) {
    if (err && err_sz) snprintf(err, err_sz, "%s", msg);
}

Journal_Result journal_post(db_t *db,
                            const char *org_unit_id,
                            const char *entry_date,
                            const char *source_type,
                            const char *source_id,
                            const char *description,
                            const char *user_id,
                            const Journal_Line *lines,
                            size_t line_count,
                            char *err, size_t err_sz)
{
    if (!db || !org_unit_id || !entry_date || strlen(entry_date) < 10
        || !source_type || !description || !user_id || !lines
        || line_count < 2) {
        jerr(err, err_sz, "journal_post: bad arguments (need >= 2 lines)");
        return JOURNAL_VIOLATION;
    }

    // 1) debits must equal credits and exceed zero, in base KHR.
    long long debits = 0, credits = 0;
    for (size_t i = 0; i < line_count; ++i) {
        if (lines[i].is_debit) debits += lines[i].base_amount_khr;
        else                   credits += lines[i].base_amount_khr;
    }
    if (debits <= 0 || debits != credits) {
        jerr(err, err_sz,
             "Journal entry debits and credits must balance and exceed zero");
        return JOURNAL_VIOLATION;
    }

    // 2) the fiscal period covering entry_date must exist and be OPEN.
    char period_id[40] = {0};
    {
        static const char *const q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT id, status FROM fiscal_periods "
                             "WHERE ? >= start_date AND ? <= end_date "
                             "ORDER BY start_date ASC LIMIT 1;",
            [SQL_MYSQL]    = "SELECT id, status FROM fiscal_periods "
                             "WHERE ? >= start_date AND ? <= end_date "
                             "ORDER BY start_date ASC LIMIT 1;",
            [SQL_POSTGRES] = "SELECT id, status FROM fiscal_periods "
                             "WHERE $1 >= start_date AND $2 <= end_date "
                             "ORDER BY start_date ASC LIMIT 1;",
        };
        char status[16] = {0};
        bool bound = false, got = false;
        Sql_Step stepped = SQL_DONE;
        sql_stmt st = {0};
        bound = sql_prepare(db, q[db->lang], &st)
             && sql_bind(&st, 1, SQL_SV(sv_from_cstr(entry_date)))
             && sql_bind(&st, 2, SQL_SV(sv_from_cstr(entry_date)));
        if (bound) {
            stepped = sql_step(&st);
            if (stepped == SQL_ROW) {
                const char *id  = sql_col_text(&st, 0);
                const char *stt = sql_col_text(&st, 1);
                if (id)  snprintf(period_id, sizeof period_id, "%s", id);
                if (stt) snprintf(status, sizeof status, "%s", stt);
                got = period_id[0] != '\0';
            }
        }
        sql_finalize(&st);
        if (!bound || stepped == SQL_ERROR) {
            jerr(err, err_sz, "Could not read the fiscal period");
            return JOURNAL_VIOLATION;
        }
        if (!got) return JOURNAL_NO_PERIOD; // nothing written yet
        if (strcmp(status, "OPEN") != 0) {
            jerr(err, err_sz, "Cannot post into non-OPEN fiscal period");
            return JOURNAL_VIOLATION;
        }
    }

    // 3) every account must exist, be postable and active.
    for (size_t i = 0; i < line_count; ++i) {
        static const char *const q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT is_postable, is_active "
                             "FROM chart_of_accounts WHERE id = ?;",
            [SQL_MYSQL]    = "SELECT is_postable, is_active "
                             "FROM chart_of_accounts WHERE id = ?;",
            [SQL_POSTGRES] = "SELECT is_postable, is_active "
                             "FROM chart_of_accounts WHERE id = $1;",
        };
        bool ok = false;
        sql_stmt st = {0};
        if (sql_prepare(db, q[db->lang], &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(lines[i].account_id)))
            && sql_step(&st) == SQL_ROW) {
            const char *p = sql_col_text(&st, 0);
            const char *a = sql_col_text(&st, 1);
            ok = p && a && strcmp(p, "0") != 0 && strcmp(a, "0") != 0;
        }
        sql_finalize(&st);
        if (!ok) {
            jerr(err, err_sz,
                 "Journal entry contains non-postable or inactive account");
            return JOURNAL_VIOLATION;
        }
    }

    // 4) entry_no: JE-YYYY-NNNN from the current maximum for that year.
    char entry_no[32];
    {
        char year[8] = {0};
        memcpy(year, entry_date, 4);
        char pat[32];
        snprintf(pat, sizeof pat, "JE-%s-%%", year);
        int next = 1;
        static const char *const q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT entry_no FROM journal_entries "
                             "WHERE entry_no LIKE ? "
                             "ORDER BY entry_no DESC LIMIT 1;",
            [SQL_MYSQL]    = "SELECT entry_no FROM journal_entries "
                             "WHERE entry_no LIKE ? "
                             "ORDER BY entry_no DESC LIMIT 1;",
            [SQL_POSTGRES] = "SELECT entry_no FROM journal_entries "
                             "WHERE entry_no LIKE $1 "
                             "ORDER BY entry_no DESC LIMIT 1;",
        };
        sql_stmt st = {0};
        if (sql_prepare(db, q[db->lang], &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(pat)))
            && sql_step(&st) == SQL_ROW) {
            const char *no = sql_col_text(&st, 0);
            const char *dash = no ? strrchr(no, '-') : NULL;
            if (dash) {
                int v = atoi(dash + 1);
                if (v >= next) next = v + 1;
            }
        }
        sql_finalize(&st);
        snprintf(entry_no, sizeof entry_no, "JE-%s-%04d", year, next);
    }

    // 5) header as DRAFT - trg_je_prevent_insert_posted rejects a direct
    // non-DRAFT insert, so every dialect goes through the same path.
    char je_id[37];
    if (!webc_uuid(je_id)) {
        jerr(err, err_sz, "Could not allocate a journal entry id");
        return JOURNAL_VIOLATION;
    }
    {
        static const char *const q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "INSERT INTO journal_entries "
                "(id, entry_no, org_unit_id, period_id, entry_date, "
                 "source_type, source_id, description, status, created_by) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, 'DRAFT', ?);",
            [SQL_MYSQL]    = "INSERT INTO journal_entries "
                "(id, entry_no, org_unit_id, period_id, entry_date, "
                 "source_type, source_id, description, status, created_by) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, 'DRAFT', ?);",
            [SQL_POSTGRES] = "INSERT INTO journal_entries "
                "(id, entry_no, org_unit_id, period_id, entry_date, "
                 "source_type, source_id, description, status, created_by) "
                "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, 'DRAFT', $9);",
        };
        sql_val sid = source_id && source_id[0]
            ? SQL_SV(sv_from_cstr(source_id)) : SQL_NIL();
        sql_stmt st = {0};
        bool ok = sql_prepare(db, q[db->lang], &st)
               && sql_bind(&st, 1, SQL_SV(sv_from_cstr(je_id)))
               && sql_bind(&st, 2, SQL_SV(sv_from_cstr(entry_no)))
               && sql_bind(&st, 3, SQL_SV(sv_from_cstr(org_unit_id)))
               && sql_bind(&st, 4, SQL_SV(sv_from_cstr(period_id)))
               && sql_bind(&st, 5, SQL_SV(sv_from_cstr(entry_date)))
               && sql_bind(&st, 6, SQL_SV(sv_from_cstr(source_type)))
               && sql_bind(&st, 7, sid)
               && sql_bind(&st, 8, SQL_SV(sv_from_cstr(description)))
               && sql_bind(&st, 9, SQL_SV(sv_from_cstr(user_id)))
               && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            jerr(err, err_sz, "Could not insert the journal header");
            return JOURNAL_VIOLATION;
        }
    }

    // 6) one journal_lines row per line (memo stays NULL).
    for (size_t i = 0; i < line_count; ++i) {
        char jl_id[37];
        if (!webc_uuid(jl_id)) {
            jerr(err, err_sz, "Could not allocate a journal line id");
            return JOURNAL_VIOLATION;
        }
        static const char *const q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "INSERT INTO journal_lines "
                "(id, journal_entry_id, line_no, account_id, entry_type, "
                 "currency_code, amount_minor, fx_rate_x100, base_amount_khr) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
            [SQL_MYSQL]    = "INSERT INTO journal_lines "
                "(id, journal_entry_id, line_no, account_id, entry_type, "
                 "currency_code, amount_minor, fx_rate_x100, base_amount_khr) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
            [SQL_POSTGRES] = "INSERT INTO journal_lines "
                "(id, journal_entry_id, line_no, account_id, entry_type, "
                 "currency_code, amount_minor, fx_rate_x100, base_amount_khr) "
                "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9);",
        };
        char line_no[24];
        char amount[24], fx[24], base[24];
        snprintf(line_no, sizeof line_no, "%zu", i + 1);
        snprintf(amount, sizeof amount, "%lld", lines[i].amount_minor);
        snprintf(fx, sizeof fx, "%lld", lines[i].fx_rate_x100);
        snprintf(base, sizeof base, "%lld", lines[i].base_amount_khr);
        sql_stmt st = {0};
        bool ok = sql_prepare(db, q[db->lang], &st)
               && sql_bind(&st, 1, SQL_SV(sv_from_cstr(jl_id)))
               && sql_bind(&st, 2, SQL_SV(sv_from_cstr(je_id)))
               && sql_bind(&st, 3, SQL_SV(sv_from_cstr(line_no)))
               && sql_bind(&st, 4, SQL_SV(sv_from_cstr(lines[i].account_id)))
               && sql_bind(&st, 5, SQL_SV(sv_from_cstr(
                       lines[i].is_debit ? "DEBIT" : "CREDIT")))
               && sql_bind(&st, 6, SQL_SV(sv_from_cstr(lines[i].currency)))
               && sql_bind(&st, 7, SQL_SV(sv_from_cstr(amount)))
               && sql_bind(&st, 8, SQL_SV(sv_from_cstr(fx)))
               && sql_bind(&st, 9, SQL_SV(sv_from_cstr(base)))
               && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            jerr(err, err_sz, "Could not insert a journal line");
            return JOURNAL_VIOLATION;
        }
    }

    // 7) DRAFT -> POSTED (the sqlite trigger re-validates on this UPDATE;
    // on mysql/postgres the C checks above are the only guard).
    {
        static const char *const q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "UPDATE journal_entries SET status = 'POSTED', "
                "posted_by = ?, "
                "posted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                "WHERE id = ? AND status = 'DRAFT';",
            [SQL_MYSQL]    = "UPDATE journal_entries SET status = 'POSTED', "
                "posted_by = ?, posted_at = UTC_TIMESTAMP() "
                "WHERE id = ? AND status = 'DRAFT';",
            [SQL_POSTGRES] = "UPDATE journal_entries SET status = 'POSTED', "
                "posted_by = $1, posted_at = now() "
                "WHERE id = $2 AND status = 'DRAFT';",
        };
        sql_stmt st = {0};
        bool ok = sql_prepare(db, q[db->lang], &st)
               && sql_bind(&st, 1, SQL_SV(sv_from_cstr(user_id)))
               && sql_bind(&st, 2, SQL_SV(sv_from_cstr(je_id)))
               && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            jerr(err, err_sz, "Journal entry failed validation on post");
            return JOURNAL_VIOLATION;
        }
    }
    return JOURNAL_OK;
}
