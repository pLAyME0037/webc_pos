#include "finance.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "third_party/nob/nob.h"
#include "src/auth/auth.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"
#include "src/i18n/i18n.h"
#include "src/layout/footer.h"
#include "src/layout/header.h"
#include "src/layout/master_child.h"

// Workspace toolbar (design rule from master_child.h: classes must already
// exist under display/ - these are the statement bar's classes). The seven
// statements + Periods live in the shared display/component/statement_bar.h
// template, which also renders at the top of every /reports/*.html view
// page, so the tabs no longer vanish when a statement opens. Built at
// render time: a file-scope `const char *` initializer runs before the DB
// exists, so the labels go through tr() here instead (Stage 7).
static const char *md_finance_toolbar(void) {
    String_Builder buf = {0};
    String_Builder *sb = &buf;
    const char *bar_active = NULL; // the workspace itself is not a statement
#include "build/h_to_html/component/statement_bar.h"
    sb_append_null(&buf);
    const char *bar = temp_strdup(buf.items ? buf.items : "");
    sb_free(buf);
    return bar;
}

MD_Columns md_finance_columns = MD_COLS_INIT(
    { .name = "org_unit_id", .label = "Org", .flags = COL_TYPE_FK_SELECT,
      .fk_table = "org_units", .fk_label = "ou_name" },
    { .name = "entry_no", .label = "Entry", .flags = COL_TYPE_TEXT },
    MD_STACK("Source",
        MD_FIELD("source_type", "Type", COL_TYPE_TEXT),  // POS_SALE | VENDOR_BILL | MANUAL_ADJ | ...
        MD_FIELD("status", "Status", COL_TYPE_TEXT)      // DRAFT | POSTED | REVERSED
    ),
    { .name = "entry_date", .label = "Date", .flags = COL_TYPE_TEXT },
    { .name = "description", .label = "Description", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
);

void serve_pos_finance(Serve_Context *sc) {
    // file-scope would not allow the by-value .cols copy (non-constant
    // initializer); every other module keeps children in the serve fn.
    MD_ChildTab md_finance_children[] = {
        {
            .table        = "journal_lines",
            .title        = "Lines",
            .fk_column    = "journal_entry_id",
            .id_column    = "id",
            .crud_path    = "/pos/journal_lines", // never POSTed: read_only hides the forms
            .cols         = MD_COLS(
                { .name = "line_no", .label = "Line", .flags = COL_TYPE_NUM },
                { .name = "account_id", .label = "Account", .flags = COL_TYPE_FK_SELECT,
                .fk_table = "chart_of_accounts", .fk_label = "account_code",
                .fk_no_soft_delete = 1 }, // chart_of_accounts has no deleted_at
                { .name = "entry_type", .label = "Dr/Cr", .flags = COL_TYPE_TEXT },
                { .name = "amount_minor", .label = "Amount", .flags = COL_TYPE_NUM },
                { .name = "base_amount_khr", .label = "KHR", .flags = COL_TYPE_NUM },
                { .name = "memo", .label = "Memo", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
            ),
            .soft_delete  = 0, // journal history has no deleted_at
            .no_delete    = 1,
        },
    };

    MD_MasterConfig config = {
        .table          = "journal_entries",
        .title          = "Finance",
        .id_column      = "id",
        .crud_path      = "/pos/finance",
        .cols           = md_finance_columns,
        .children       = md_finance_children,
        .children_count = ARRAY_LEN(md_finance_children),
        .read_only      = 1,
        .soft_delete    = 0,
        .no_delete      = 1,
        .toolbar_html   = md_finance_toolbar(),
        // Deep link from the finance workspace queue: draft entries
        .flag_params    = (const char *const[]){ "status", NULL },
        .flag_where     = (const char *const[]){ "status = '{v}'", NULL },
    };
    serve_master_child(sc, &config);
}

// =========================================================================
// Stage 5: /pos/finance/periods -- fiscal period list + lock button, and
// POST /pos/finance/periods/<id>/lock. The lock is guarded twice: this
// handler pre-checks DRAFT entries for a friendly 400, and
// trg_fp_lock_guard (0016) aborts the UPDATE itself if anything slipped
// through (or locked_by is NULL). Unlocking is deliberately NOT routed:
// a closed period stays closed (tests restore it with direct SQL).
// =========================================================================

// A small status page (message + back link) for the lock handler's
// refusals - friendlier than the bare serve_error() body.
static void finance_msg_page(Serve_Context *sc, int status, const char *msg) {
    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Finance Periods", "/pos/finance/periods");
    sb_append_cstr(sb, "<section class=\"px-4 py-3 max-w-3xl\">"
                       "<p class=\"text-sm text-red-600 dark:text-red-400 "
                       "mb-2\">");
    sb_append_cstr(sb, msg);
    sb_append_cstr(sb, "</p>"
                       "<a class=\"text-indigo-600 hover:underline "
                       "font-medium\" href=\"/pos/finance/periods\">");
    sb_append_cstr(sb, tr("common.back", "ត្រឡប់ក្រោយ"));
    sb_append_cstr(sb, "</a>"
                       "</section>");
    render_page_footer(sb);
    http_render_response(sc, status, "text/html", sb_to_sv(*sb));
}

void serve_pos_finance_periods(Serve_Context *sc) {
    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    sql_stmt stmt = {0};
    if (!sql_prepare(db,
                     "SELECT id, period_code, start_date, end_date, "
                     "status, COALESCE(locked_by, ''), "
                     "COALESCE(locked_at, '') "
                     "FROM fiscal_periods ORDER BY period_code",
                     &stmt)) {
        db_close(db);
        serve_error(sc, 500);
        return;
    }

    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Finance Periods", "/pos/finance/periods");
    sb_append_cstr(sb,
        "<section class=\"px-4 py-3 max-w-3xl\">"
        "<p class=\"text-sm mb-2\">"
        "<a class=\"text-indigo-600 hover:underline font-medium\" "
        "href=\"/pos/finance\">Finance</a></p>"
        "<table class=\"w-full text-left border-collapse text-sm\">"
        "<thead class=\"cat:bg-gray-200 "
        "cat:text-gray-700\">"
        "<tr class=\"border-b cat:border-gray-300\">"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">Period</th>"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">From</th>"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">To</th>"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">Status</th>"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">Locked by</th>"
        "<th class=\"px-3 py-1.5 w-24\"></th>"
        "</tr></thead><tbody>");

    while (sql_step(&stmt) == SQL_ROW) {
        const char *pid       = sql_col_text(&stmt, 0);
        const char *code      = sql_col_text(&stmt, 1);
        const char *start     = sql_col_text(&stmt, 2);
        const char *end       = sql_col_text(&stmt, 3);
        const char *status    = sql_col_text(&stmt, 4);
        const char *locked_by = sql_col_text(&stmt, 5);
        bool open = status && strcmp(status, "OPEN") == 0;

        const char *status_txt = "";
        if (status) {
            if (open) {
                status_txt = tr("finance.status_open", "បើក");
            } else if (strcmp(status, "LOCKED") == 0) {
                status_txt = tr("finance.status_locked", "ចាក់សោ");
            } else {
                status_txt = tr("finance.status_closed", "កំពុងបិទ");
            }
        }
        const char *code_s = "";
        if (code) code_s = code;
        const char *start_s = "";
        if (start) start_s = start;
        const char *end_s = "";
        if (end) end_s = end;
        const char *locked_s = "";
        if (locked_by) locked_s = locked_by;
        sb_append_cstr(sb, "<tr class=\"border-b cat:border-gray-300 "
                           "\">"
                           "<td class=\"px-3 py-1.5\">");
        sb_append_html_escaped(sb, code_s);
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        sb_append_html_escaped(sb, start_s);
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        sb_append_html_escaped(sb, end_s);
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        sb_append_html_escaped(sb, status_txt);
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        sb_append_html_escaped(sb, locked_s);
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        if (open && pid) {
            sb_append_cstr(sb, "<form method=\"POST\" "
                               "action=\"/pos/finance/periods/");
            sb_append_html_escaped(sb, pid);
            sb_append_cstr(sb, "/lock\" class=\"inline\">"
                               "<button type=\"submit\" "
                               "class=\"px-2 py-1.5 font-medium "
                               "cat:bg-blue cat:text-gray-50\">");
            sb_append_cstr(sb, tr("finance.lock_btn", "ចាក់សោ"));
            sb_append_cstr(sb, "</button>"
                               "</form>");
        }
        sb_append_cstr(sb, "</td></tr>");
    }
    sql_finalize(&stmt);
    db_close(db);

    sb_append_cstr(sb, "</tbody></table></section>");
    render_page_footer(sb);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}

void serve_pos_finance_lock(Serve_Context *sc) {
     // /pos/finance/periods/<id>/lock -- <id> is fiscal_periods.id
     // (FP-2026-06). route_id_parse() already charset-checked it, but it
     // still travels as a bound parameter, never string-concatenated.
     String_View idv = sc->route_id.raw;
     if (!idv.count || idv.count >= 64) {
         serve_error(sc, 400);
         return;
     }

     const Auth_User *user = auth_current_user();
     if (!user || !user->id || !user->id[0]) {
         serve_error(sc, 401);
         return;
     }

     db_t *db = open_webc_db();
     if (!db) {
         serve_error(sc, 500);
         return;
     }

     // 1) The period must exist (and we learn its status for idempotency).
     static const char *const q_stat[SQL_LANG_COUNT] = {
         [SQL_SQLITE]   = "SELECT status FROM fiscal_periods WHERE id = ?;",
         [SQL_MYSQL]    = "SELECT status FROM fiscal_periods WHERE id = ?;",
         [SQL_POSTGRES] = "SELECT status FROM fiscal_periods WHERE id = $1;",
     };
     sql_stmt st = {0};
     char status[16] = {0};
     if (!sql_prepare(db, q_stat[db->lang], &st)) {
         db_close(db);
         serve_error(sc, 500);
         return;
     }
     if (!sql_bind(&st, 1, SQL_SV(idv))) {
         sql_finalize(&st);
         db_close(db);
         serve_error(sc, 500);
         return;
     }
     if (sql_step(&st) != SQL_ROW) {
         sql_finalize(&st);
         db_close(db);
         serve_error(sc, 404);
         return;
     }
     const char *cur = sql_col_text(&st, 0);
     if (cur) {
         snprintf(status, sizeof status, "%s", cur);
     }
     sql_finalize(&st);

     if (strcmp(status, "LOCKED") == 0) {
         db_close(db);
         http_render_redirect(sc, 303, "/pos/finance/periods"); // idempotent
         return;
     }

     // 2) Friendly pre-check: a period holding DRAFT entries cannot lock
     //    (trg_fp_lock_guard would abort the UPDATE anyway; this turns that
     //    abort into a readable page).
     static const char *const q_draft[SQL_LANG_COUNT] = {
         [SQL_SQLITE]   = "SELECT COUNT(*) FROM journal_entries "
                          "WHERE period_id = ? AND status = 'DRAFT';",
         [SQL_MYSQL]    = "SELECT COUNT(*) FROM journal_entries "
                          "WHERE period_id = ? AND status = 'DRAFT';",
         [SQL_POSTGRES] = "SELECT COUNT(*) FROM journal_entries "
                          "WHERE period_id = $1 AND status = 'DRAFT';",
     };
     if (!sql_prepare(db, q_draft[db->lang], &st)) {
         db_close(db);
         serve_error(sc, 500);
         return;
     }
     if (!sql_bind(&st, 1, SQL_SV(idv)) || sql_step(&st) != SQL_ROW) {
         sql_finalize(&st);
         db_close(db);
         serve_error(sc, 500);
         return;
     }
     long long drafts = 0;
     {
         const char *cnt = sql_col_text(&st, 0);
         if (cnt) drafts = atoll(cnt);
     }
     sql_finalize(&st);
     if (drafts > 0) {
         db_close(db);
         finance_msg_page(sc, 400,
                          tr("finance.err_lock_draft",
                             "មិនអាចចាក់សោបានទេ៖ រយៈពេលនេះនៅមាន"
                             "សេចក្តីព្រាង (DRAFT)។"));
         return;
     }

     // 3) Lock it. trg_fp_lock_guard re-checks locked_by + DRAFTs on this
     //    very UPDATE, so a race cannot slip a draft past step 2.
     static const char *const q_lock[SQL_LANG_COUNT] = {
         [SQL_SQLITE]   = "UPDATE fiscal_periods "
                          "SET status = 'LOCKED', locked_by = ?, "
                          "locked_at = strftime('%Y-%m-%dT%H:%M:%fZ','now') "
                          "WHERE id = ? AND status = 'OPEN';",
         [SQL_MYSQL]    = "UPDATE fiscal_periods "
                          "SET status = 'LOCKED', locked_by = ?, "
                          "locked_at = UTC_TIMESTAMP() "
                          "WHERE id = ? AND status = 'OPEN';",
         [SQL_POSTGRES] = "UPDATE fiscal_periods "
                          "SET status = 'LOCKED', locked_by = $1, "
                          "locked_at = now() "
                          "WHERE id = $2 AND status = 'OPEN';",
     };
     if (!sql_prepare(db, q_lock[db->lang], &st)) {
         db_close(db);
         serve_error(sc, 500);
         return;
     }
     if (!sql_bind(&st, 1, SQL_SV(sv_from_cstr(user->id)))
         || !sql_bind(&st, 2, SQL_SV(idv))) {
         sql_finalize(&st);
         db_close(db);
         serve_error(sc, 500);
         return;
     }
     Sql_Step rc = sql_step(&st);
     sql_finalize(&st);
     db_close(db);
     if (rc == SQL_ERROR) {
         finance_msg_page(sc, 400,
                          tr("finance.err_lock_draft",
                             "មិនអាចចាក់សោបានទេ៖ រយៈពេលនេះនៅមាន"
                             "សេចក្តីព្រាង (DRAFT)។"));
         return;
     }

     http_render_redirect(sc, 303, "/pos/finance/periods");
}
