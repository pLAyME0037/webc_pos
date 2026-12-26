#include "receive.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "src/platform/platform.h"
#include "third_party/nob/nob.h"
#include "src/auth/auth.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"
#include "src/i18n/i18n.h"
#include "src/layout/footer.h"
#include "src/layout/header.h"
#include "src/pos/journal.h"
#include "src/pos/stock_flow.h"

// =========================================================================
// GRN receiving, dev env only (wiki/finance.md 4.2 + Stage 7). One
// business event = one transaction: validate every entered quantity
// against the PO first (a bad line never half-applies), then the receipt,
// the funnel moves (stock_move_ex with skip_journal), the ONE
// consolidated journal and the PO status flip commit together.
// =========================================================================

// A PO line count beyond this is a data error, not a receiving form.
#define RECEIVE_MAX_LINES 64

// Statuses a PO can still be received against (purchase_orders CHECK).
static bool receive_po_open(const char *status) {
    return status
        && (!strcmp(status, "APPROVED")
        || !strcmp(status, "PARTIAL_RECEIVED"));
}

// Friendly status page (message + back link) for the confirm handler's
// refusals - friendlier than the bare serve_error() body, the same shape
// as finance.c's lock page.
static void receive_msg_page(Serve_Context *sc, int status, const char *msg) {
    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Receive Stock", "/pos/receive");
    sb_append_cstr(sb, "<section class=\"px-4 py-3 max-w-3xl\">"
                       "<p class=\"text-sm text-red-600 dark:text-red-400 "
                       "mb-2\">");
    sb_append_html_escaped(sb, msg);
    sb_append_cstr(sb, "</p>"
                       "<a class=\"text-indigo-600 hover:underline "
                       "font-medium\" href=\"/pos/receive\">");
    sb_append_cstr(sb, tr("common.back", "ត្រឡប់ក្រោយ"));
    sb_append_cstr(sb, "</a>"
                       "</section>");
    render_page_footer(sb);
    http_render_response(sc, status, "text/html", sb_to_sv(*sb));
}

// Strict integer for a receive quantity: digits only (a "-5" or "abc"
// field is a rejected submission, never silently clamped). False with
// *invalid when the value is present but not a plain integer.
static bool receive_qty_parse(String_View v, long long *out, bool *invalid) {
    if (!v.count) return false; // blank / absent line: receive nothing
    if (v.count > 15) { *invalid = true; return false; }
    long long n = 0;
    for (size_t i = 0; i < v.count; ++i) {
        char ch = v.data[i];
        if (ch < '0' || ch > '9') { *invalid = true; return false; }
        n = n * 10 + (ch - '0');
    }
    *out = n;
    return true;
}

// -------------------------------------------------------------------------
// GET /pos/receive[?po=<id>] - open PO list, or one PO's receive form.
// -------------------------------------------------------------------------
void serve_pos_receive(Serve_Context *sc) {
    String_View po = sv_from_cstr("");
    if (form_find(sc->query_string, "po", &po) && po.count) {
        if (po.count >= 64) { serve_error(sc, 400); return; }

        db_t *db = db_acquire(DB_PRIMARY);
        if (!db) { serve_error(sc, 500); return; }

        // The PO header (any status: a just-received PO still renders,
        // read-only, so the redirect after confirm shows the result).
        char status[32] = {0}, po_number[40] = {0}, vendor[120] = {0};
        {
            sql_stmt st = {0};
            bool got = false;
            if (sql_prepare(db,
                    "SELECT po.status, po.po_number, v.vendor_name "
                    "FROM purchase_orders po "
                    "JOIN vendors v ON v.id = po.vendor_id "
                    "WHERE po.id = ?", &st)
                && sql_bind(&st, 1, SQL_SV(po))
                && sql_step(&st) == SQL_ROW) {
                const char *s0 = sql_col_text(&st, 0);
                const char *s1 = sql_col_text(&st, 1);
                const char *s2 = sql_col_text(&st, 2);
                snprintf(status, sizeof status, "%s", s0 ? s0 : "");
                snprintf(po_number, sizeof po_number, "%s", s1 ? s1 : "");
                snprintf(vendor, sizeof vendor, "%s", s2 ? s2 : "");
                got = true;
            }
            sql_finalize(&st);
            if (!got) {
                db_release(db);
                serve_error(sc, 404);
                return;
            }
        }
        bool open = receive_po_open(status);

        String_Builder *sb = &sc->body;
        sb->count = 0;
        render_page_header(sb, "Receive Stock", "/pos/receive");
        sb_append_cstr(sb,
            "<section class=\"px-4 py-3 max-w-3xl\">"
            "<p class=\"text-sm mb-2\">"
            "<a class=\"text-indigo-600 hover:underline font-medium\" "
            "href=\"/pos/receive\">Purchase orders</a></p>"
            "<div class=\"flex items-center gap-2 mb-2\">"
            "<span class=\"text-base font-semibold\">");
        sb_append_html_escaped(sb, po_number);
        sb_append_cstr(sb, "</span>"
            "<span class=\"text-sm cat:text-gray-600\">");
        sb_append_html_escaped(sb, vendor);
        sb_append_cstr(sb, "</span>"
            "<span class=\"px-1.5 py-0.5 text-xs font-medium "
            "cat:bg-gray-200 rounded\">");
        sb_append_html_escaped(sb, status);
        sb_append_cstr(sb, "</span></div>");

        if (!open) {
            sb_append_cstr(sb,
                "<p class=\"text-sm cat:text-gray-500 mb-2\">This purchase "
                "order is not open for receiving.</p>");
        }

        // Lines: ordered / received / remaining + the qty input.
        sql_stmt st = {0};
        if (!sql_prepare(db,
                         "SELECT i.id, p.name, i.ordered_qty_milli, "
                         "i.received_qty_milli, i.unit_cost_khr "
                         "FROM purchase_order_items i "
                         "JOIN products p ON p.id = i.product_id "
                         "WHERE i.po_id = ? ORDER BY p.name", &st)
            || !sql_bind(&st, 1, SQL_SV(po))) {
            sql_finalize(&st);
            db_release(db);
            serve_error(sc, 500);
            return;
        }
        sb_append_cstr(sb,
            "<form method=\"POST\" action=\"/pos/receive/");
        sb_append_html_escaped_buf(sb, po.data, po.count);
        sb_append_cstr(sb,
            "/confirm\">"
            "<table class=\"w-full text-left border-collapse text-sm\">"
            "<thead class=\"cat:bg-gray-200 "
            " cat:text-gray-700\">"
            "<tr class=\"border-b cat:border-gray-300\">"
            "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
            "tracking-wide\">Product</th>"
            "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
            "tracking-wide\">Ordered</th>"
            "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
            "tracking-wide\">Received</th>"
            "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
            "tracking-wide\">Remaining</th>"
            "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
            "tracking-wide\">Unit cost (KHR)</th>"
            "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
            "tracking-wide\">Receive qty (milli)</th>"
            "</tr></thead><tbody>");
        while (sql_step(&st) == SQL_ROW) {
            const char *iid = sql_col_text(&st, 0);
            const char *name = sql_col_text(&st, 1);
            long long ordered = sql_col_int64(&st, 2);
            long long recvd = sql_col_int64(&st, 3);
            long long cost = sql_col_int64(&st, 4);
            long long remain = ordered - recvd;
            if (remain < 0) remain = 0;
            sb_append_cstr(sb, "<tr class=\"border-b cat:border-gray-300 "
                               "\">"
                               "<td class=\"px-3 py-1.5\">");
            sb_append_html_escaped(sb, name ? name : "");
            sb_append_cstr(sb, "</td>"
                "<td class=\"px-3 py-1.5\">");
            sb_appendf(sb, "%lld", ordered);
            sb_append_cstr(sb, "</td>"
                "<td class=\"px-3 py-1.5\">");
            sb_appendf(sb, "%lld", recvd);
            sb_append_cstr(sb, "</td>"
                "<td class=\"px-3 py-1.5\">");
            sb_appendf(sb, "%lld", remain);
            sb_append_cstr(sb, "</td>"
                "<td class=\"px-3 py-1.5\">");
            sb_appendf(sb, "%lld", cost);
            sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
            if (open && remain > 0 && iid) {
                sb_append_cstr(sb, "<input type=\"number\" name=\"recv_");
                sb_append_sv(sb, sv_from_cstr(iid));
                sb_append_cstr(sb, "\" value=\"");
                sb_appendf(sb, "%lld", remain);
                sb_append_cstr(sb,
                    "\" min=\"0\" step=\"1\" "
                    "class=\"w-28 px-2 py-1 border cat:border-gray-300 "
                    "cat:bg-gray-50  "
                    "rounded text-sm\">");
            } else {
                sb_append_cstr(sb, "—");
            }
            sb_append_cstr(sb, "</td></tr>");
        }
        sql_finalize(&st);
        sb_append_cstr(sb, "</tbody></table>");
        if (open) {
            sb_append_cstr(sb,
                "<p class=\"text-xs cat:text-gray-500 mt-2\">Quantities are "
                "milli-units (1000 = 1). Blank lines are skipped; a line "
                "cannot receive more than its remaining quantity.</p>"
                "<button type=\"submit\" class=\"mt-2 px-3 py-1.5 "
                "font-medium cat:bg-blue cat:text-gray-50\">Receive</button>");
        }
        sb_append_cstr(sb, "</form>");

        // Receipt history for this PO.
        {
            sql_stmt hst = {0};
            if (sql_prepare(db,
                    "SELECT grn_number, received_at FROM goods_receipts "
                    "WHERE po_id = ? ORDER BY received_at DESC, grn_number "
                    "DESC", &hst)
                && sql_bind(&hst, 1, SQL_SV(po))) {
                bool any = false;
                while (sql_step(&hst) == SQL_ROW) {
                    if (!any) {
                        sb_append_cstr(sb,
                            "<p class=\"text-xs font-semibold uppercase "
                            "tracking-wide cat:text-gray-500 mt-4 mb-1\">"
                            "Receipts</p><ul class=\"text-sm list-disc "
                            "pl-5\">");
                        any = true;
                    }
                    const char *num = sql_col_text(&hst, 0);
                    const char *at = sql_col_text(&hst, 1);
                    sb_append_cstr(sb, "<li>");
                    sb_append_html_escaped(sb, num ? num : "");
                    if (at && at[0]) {
                        sb_append_cstr(sb, " · ");
                        sb_append_html_escaped(sb, at);
                    }
                    sb_append_cstr(sb, "</li>");
                }
                if (any) sb_append_cstr(sb, "</ul>");
            }
            sql_finalize(&hst);
        }

        db_release(db);
        sb_append_cstr(sb, "</section>");
        render_page_footer(sb);
        http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
        return;
    }

    // ---- open PO list ----------------------------------------------------
    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) { serve_error(sc, 500); return; }

    sql_stmt st = {0};
    if (!sql_prepare(db,
            "SELECT po.id, po.po_number, v.vendor_name, po.status, "
            "(SELECT COUNT(*) FROM purchase_order_items i "
             "WHERE i.po_id = po.id) "
            "FROM purchase_orders po "
            "JOIN vendors v ON v.id = po.vendor_id "
            "WHERE po.status IN ('APPROVED', 'PARTIAL_RECEIVED') "
            "ORDER BY po.po_number", &st)) {
        db_release(db);
        serve_error(sc, 500);
        return;
    }

    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Receive Stock", "/pos/receive");
    sb_append_cstr(sb,
        "<section class=\"px-4 py-3 max-w-3xl\">"
        "<p class=\"text-sm mb-2\">Open purchase orders awaiting "
        "receipt.</p>"
        "<table class=\"w-full text-left border-collapse text-sm\">"
        "<thead class=\"cat:bg-gray-200 "
        "cat:text-gray-700\">"
        "<tr class=\"border-b cat:border-gray-300\">"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">PO</th>"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">Vendor</th>"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">Status</th>"
        "<th class=\"px-3 py-1.5 font-medium text-xs uppercase "
        "tracking-wide\">Lines</th>"
        "<th class=\"px-3 py-1.5 w-24\"></th>"
        "</tr></thead><tbody>");
    size_t nrow = 0;
    while (sql_step(&st) == SQL_ROW) {
        const char *id = sql_col_text(&st, 0);
        const char *num = sql_col_text(&st, 1);
        const char *vend = sql_col_text(&st, 2);
        const char *status = sql_col_text(&st, 3);
        long long lines = sql_col_int64(&st, 4);
        ++nrow;
        sb_append_cstr(sb, "<tr class=\"border-b cat:border-gray-300 "
                           "\">"
                           "<td class=\"px-3 py-1.5\">");
        sb_append_html_escaped(sb, num ? num : "");
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        sb_append_html_escaped(sb, vend ? vend : "");
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        sb_append_cstr(sb, status ? status : "");
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        sb_appendf(sb, "%lld", lines);
        sb_append_cstr(sb, "</td><td class=\"px-3 py-1.5\">");
        if (id) {
            sb_append_cstr(sb, "<a class=\"text-indigo-600 hover:underline "
                               "font-medium\" href=\"/pos/receive?po=");
            sb_append_html_escaped(sb, id);
            sb_append_cstr(sb, "\">Receive →</a>");
        }
        sb_append_cstr(sb, "</td></tr>");
    }
    sql_finalize(&st);
    db_release(db);
    if (nrow == 0) {
        sb_append_cstr(sb, "<tr><td colspan=\"5\" class=\"px-3 py-3 "
                           "text-center cat:text-gray-500\">No purchase "
                           "orders awaiting receipt.</td></tr>");
    }
    sb_append_cstr(sb, "</tbody></table></section>");
    render_page_footer(sb);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}

// -------------------------------------------------------------------------
// POST /pos/receive/<po_id>/confirm - the GRN itself.
// -------------------------------------------------------------------------
void serve_pos_receive_confirm(Serve_Context *sc) {
    // <id> is purchase_orders.id; route_id_parse() already charset-checked
    // it, and it still travels as a bound parameter, never concatenated.
    String_View idv = sc->route_id.raw;
    if (!idv.count || idv.count >= 64) { serve_error(sc, 400); return; }

    const Auth_User *user = auth_current_user();
    if (!user || !user->id || !user->id[0]) { serve_error(sc, 401); return; }

    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) { serve_error(sc, 500); return; }

    // ---- 1. the PO must exist and still be open -------------------------
    char org[40] = {0}, vend[40] = {0}, status[32] = {0};
    char po_number[40] = {0}, vendor_name[120] = {0};
    {
        sql_stmt st = {0};
        bool got = false;
        if (sql_prepare(db,
                "SELECT po.org_unit_id, po.vendor_id, po.status, "
                "po.po_number, v.vendor_name FROM purchase_orders po "
                "JOIN vendors v ON v.id = po.vendor_id WHERE po.id = ?",
                &st)
            && sql_bind(&st, 1, SQL_SV(idv))
            && sql_step(&st) == SQL_ROW) {
            const char *s0 = sql_col_text(&st, 0);
            const char *s1 = sql_col_text(&st, 1);
            const char *s2 = sql_col_text(&st, 2);
            const char *s3 = sql_col_text(&st, 3);
            const char *s4 = sql_col_text(&st, 4);
            snprintf(org, sizeof org, "%s", s0 ? s0 : "");
            snprintf(vend, sizeof vend, "%s", s1 ? s1 : "");
            snprintf(status, sizeof status, "%s", s2 ? s2 : "");
            snprintf(po_number, sizeof po_number, "%s", s3 ? s3 : "");
            snprintf(vendor_name, sizeof vendor_name, "%s", s4 ? s4 : "");
            got = org[0] && vend[0];
        }
        sql_finalize(&st);
        if (!got) {
            db_release(db);
            serve_error(sc, 404);
            return;
        }
    }
    if (!receive_po_open(status)) {
        db_release(db);
        receive_msg_page(sc, 400,
            "This purchase order is not open for receiving (only "
            "APPROVED or PARTIAL_RECEIVED orders can receive stock).");
        return;
    }

    // ---- 2. parse + validate EVERY line before any write ----------------
    typedef struct {
        char      item_id[40];
        char      product_id[40];
        char      variant_id[40];
        char      product_name[120];
        long long qty;
        long long unit_cost_khr;
    } Recv_Line;
    Recv_Line lines[RECEIVE_MAX_LINES];
    size_t nlines = 0;
    {
        sql_stmt st = {0};
        if (!sql_prepare(db,
                "SELECT i.id, i.product_id, COALESCE(i.variant_id, ''), "
                "p.name, i.ordered_qty_milli, i.received_qty_milli, "
                "i.unit_cost_khr FROM purchase_order_items i "
                "JOIN products p ON p.id = i.product_id "
                "WHERE i.po_id = ? ORDER BY i.id", &st)
            || !sql_bind(&st, 1, SQL_SV(idv))) {
            sql_finalize(&st);
            db_release(db);
            serve_error(sc, 500);
            return;
        }
        while (sql_step(&st) == SQL_ROW) {
            const char *iid = sql_col_text(&st, 0);
            const char *pid = sql_col_text(&st, 1);
            const char *vid = sql_col_text(&st, 2);
            const char *pname = sql_col_text(&st, 3);
            long long ordered = sql_col_int64(&st, 4);
            long long recvd = sql_col_int64(&st, 5);
            long long cost = sql_col_int64(&st, 6);
            if (!iid || !pid) continue;

            String_View raw = form_text(sb_to_sv(sc->request),
                                        sb_to_sv(sc->body),
                                        temp_sprintf("recv_%s", iid));
            long long qty = 0;
            bool invalid = false;
            if (!receive_qty_parse(raw, &qty, &invalid)) {
                if (invalid) {
                    sql_finalize(&st);
                    db_release(db);
                    char msg[256];
                    snprintf(msg, sizeof msg,
                             "Invalid quantity for %s: enter a whole "
                             "number of milli-units (digits only).",
                             pname ? pname : iid);
                    receive_msg_page(sc, 400, msg);
                    return;
                }
                continue; // blank line: receive nothing of it
            }
            if (qty == 0) continue;
            long long remain = ordered - recvd;
            if (qty > remain) {
                sql_finalize(&st);
                db_release(db);
                char msg[256];
                snprintf(msg, sizeof msg,
                         "Cannot receive %lld of %s: only %lld remaining "
                         "on this line.", qty, pname ? pname : iid, remain);
                receive_msg_page(sc, 400, msg);
                return;
            }
            if (nlines >= RECEIVE_MAX_LINES) {
                sql_finalize(&st);
                db_release(db);
                receive_msg_page(sc, 400,
                    "Too many lines on this purchase order to receive in "
                    "one submission.");
                return;
            }
            Recv_Line *ln = &lines[nlines++];
            snprintf(ln->item_id, sizeof ln->item_id, "%s", iid);
            snprintf(ln->product_id, sizeof ln->product_id, "%s", pid);
            snprintf(ln->variant_id, sizeof ln->variant_id, "%s",
                     vid ? vid : "");
            snprintf(ln->product_name, sizeof ln->product_name, "%s",
                     pname ? pname : "");
            ln->qty = qty;
            ln->unit_cost_khr = cost;
        }
        sql_finalize(&st);
    }
    if (nlines == 0) {
        db_release(db);
        receive_msg_page(sc, 400,
            "No quantities entered: enter at least one line's quantity "
            "to receive stock.");
        return;
    }

    // ---- 3. one transaction: GRN + funnel moves + journal + PO status ---
    if (!sql_txn_begin(db)) {
        db_release(db);
        serve_error(sc, 500);
        return;
    }

    char grn_id[40] = {0}, grn_no[40] = {0};
    if (!webc_uuid(grn_id)) {
        sql_txn_rollback(db);
        db_release(db);
        serve_error(sc, 500);
        return;
    }
    {
        char tail[40] = {0};
        if (!webc_uuid(tail)) {
            sql_txn_rollback(db);
            db_release(db);
            serve_error(sc, 500);
            return;
        }
        char *s = tail, *d = tail;
        while (*s) { if (*s != '-') *d++ = *s; ++s; }
        *d = 0;
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        snprintf(grn_no, sizeof grn_no, "GRN-%02d%02d%02d-%.8s",
                 (tmv.tm_year + 1900) % 100, tmv.tm_mon + 1, tmv.tm_mday,
                 tail);
    }

    bool fail = false;
    char fmsg[320] = {0};
    {
        sql_stmt st = {0};
        bool ok = sql_prepare(db,
                    "INSERT INTO goods_receipts (id, org_unit_id, po_id, "
                    "vendor_id, grn_number, received_by) "
                    "VALUES (?, ?, ?, ?, ?, ?)", &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(grn_id)))
            && sql_bind(&st, 2, SQL_SV(sv_from_cstr(org)))
            && sql_bind(&st, 3, SQL_SV(idv))
            && sql_bind(&st, 4, SQL_SV(sv_from_cstr(vend)))
            && sql_bind(&st, 5, SQL_SV(sv_from_cstr(grn_no)))
            && sql_bind(&st, 6, SQL_SV(sv_from_cstr(user->id)))
            && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            fail = true;
            snprintf(fmsg, sizeof fmsg, "Could not create the goods "
                     "receipt record.");
        }
    }

    // Consolidated journal: one balanced entry for the whole receipt
    // (DR 1200 Inventory / CR 2020 GRN Unbilled Clearing), built from the
    // funnel's own per-line costs so the entry ties to the lots.
    Journal_Line jl[RECEIVE_MAX_LINES * 2];
    size_t nj = 0;
    const char *note = temp_sprintf("GRN %s", grn_no);

    for (size_t i = 0; !fail && i < nlines; ++i) {
        Recv_Line *ln = &lines[i];

        // The stock row for (org, product[, variant]): prefer the exact
        // variant match, fall back to the product's default row.
        char stock_id[40] = {0};
        {
            sql_stmt st = {0};
            if (!sql_prepare(db,
                    "SELECT id, COALESCE(variant_id, '') FROM "
                    "inventory_stocks WHERE org_unit_id = ? AND "
                    "product_id = ? AND deleted_at IS NULL", &st)
                || !sql_bind(&st, 1, SQL_SV(sv_from_cstr(org)))
                || !sql_bind(&st, 2, SQL_SV(sv_from_cstr(ln->product_id)))) {
                sql_finalize(&st);
                fail = true;
                snprintf(fmsg, sizeof fmsg, "Could not look up the stock "
                         "row for %s.", ln->product_name);
                break;
            }
            char exact[40] = {0}, any[40] = {0};
            while (sql_step(&st) == SQL_ROW) {
                const char *sid = sql_col_text(&st, 0);
                const char *svid = sql_col_text(&st, 1);
                if (!sid) continue;
                if (ln->variant_id[0] && svid
                    && !strcmp(svid, ln->variant_id)) {
                    snprintf(exact, sizeof exact, "%s", sid);
                } else if (!ln->variant_id[0] && svid && !svid[0]) {
                    snprintf(exact, sizeof exact, "%s", sid);
                } else if (!any[0]) {
                    snprintf(any, sizeof any, "%s", sid);
                }
            }
            sql_finalize(&st);
            if (exact[0]) snprintf(stock_id, sizeof stock_id, "%s", exact);
            else if (any[0]) snprintf(stock_id, sizeof stock_id, "%s", any);
            else {
                fail = true;
                snprintf(fmsg, sizeof fmsg,
                         "No stock row for %s in this branch: create the "
                         "product's stock row before receiving.",
                         ln->product_name);
                break;
            }
        }

        // The funnel: quantity + ledger + GRN FIFO lot, journal suppressed
        // (the consolidated entry below owns the accounting).
        Stock_Move_Result res = {0};
        char ebuf[192] = {0};
        if (!stock_move_ex(db, stock_id, ln->qty, "GRN", grn_id,
                           ln->unit_cost_khr, user->id, note,
                           /*skip_journal=*/true, &res, ebuf,
                           sizeof ebuf)) {
            fail = true;
            snprintf(fmsg, sizeof fmsg, "%s", ebuf);
            break;
        }

        // The receipt line + the PO's received counter.
        {
            sql_stmt st = {0};
            bool ok = sql_prepare(db,
                        "INSERT INTO goods_receipt_items (grn_id, "
                        "po_item_id, product_id, variant_id, "
                        "received_qty_milli, unit_cost_khr) "
                        "VALUES (?, ?, ?, ?, ?, ?)", &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(grn_id)))
                && sql_bind(&st, 2, SQL_SV(sv_from_cstr(ln->item_id)))
                && sql_bind(&st, 3, SQL_SV(sv_from_cstr(ln->product_id)))
                && sql_bind(&st, 4, ln->variant_id[0]
                            ? SQL_SV(sv_from_cstr(ln->variant_id))
                            : SQL_NIL())
                && sql_bind(&st, 5, SQL_I(ln->qty))
                && sql_bind(&st, 6, SQL_I(ln->unit_cost_khr))
                && sql_final_step(&st);
            sql_finalize(&st);
            if (!ok) {
                fail = true;
                snprintf(fmsg, sizeof fmsg,
                         "Could not record the receipt line for %s.",
                         ln->product_name);
                break;
            }
        }
        {
            sql_stmt st = {0};
            bool ok = sql_prepare(db,
                        "UPDATE purchase_order_items SET "
                        "received_qty_milli = received_qty_milli + ? "
                        "WHERE id = ?", &st)
                && sql_bind(&st, 1, SQL_I(ln->qty))
                && sql_bind(&st, 2, SQL_SV(sv_from_cstr(ln->item_id)))
                && sql_final_step(&st);
            sql_finalize(&st);
            if (!ok) {
                fail = true;
                snprintf(fmsg, sizeof fmsg,
                         "Could not update the ordered line for %s.",
                         ln->product_name);
                break;
            }
        }

        if (res.cost_khr > 0 && nj + 2 <= sizeof jl / sizeof jl[0]) {
            long long amt = res.cost_khr;
            jl[nj++] = (Journal_Line){ "COA_1200", 1, "KHR", amt, 100, amt };
            jl[nj++] = (Journal_Line){ "COA_2020", 0, "KHR", amt, 100, amt };
        }
    }

    // ---- 4. the one consolidated journal entry --------------------------
    if (!fail && nj > 0) {
        char today[12] = {0};
        {
            time_t now = time(NULL);
            struct tm tmv;
            localtime_r(&now, &tmv);
            strftime(today, sizeof today, "%Y-%m-%d", &tmv);
        }
        const char *desc = temp_sprintf("GRN %s %s", grn_no, vendor_name);
        char jerr[192] = {0};
        Journal_Result jr = journal_post(db, org, today, "INVENTORY_ADJUST",
                                         grn_id, desc, user->id, jl, nj,
                                         jerr, sizeof jerr);
        if (jr == JOURNAL_VIOLATION) {
            fail = true;
            snprintf(fmsg, sizeof fmsg, "Receipt journal: %s", jerr);
        } else if (jr == JOURNAL_NO_PERIOD) {
            // Same tolerance as stock_move: no period covering today is a
            // configuration gap - the receipt stands, the journal waits.
            nob_log(NOB_WARNING,
                    "GRN %s: no fiscal period covers %s, journal skipped",
                    grn_no, today);
        } else {
            sql_stmt st = {0};
            if (sql_prepare(db,
                    "SELECT id FROM journal_entries WHERE source_id = ? "
                    "ORDER BY created_at DESC LIMIT 1", &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(grn_id)))
                && sql_step(&st) == SQL_ROW) {
                const char *je = sql_col_text(&st, 0);
                if (je) {
                    sql_stmt up = {0};
                    if (sql_prepare(db, "UPDATE goods_receipts SET "
                                   "journal_entry_id = ? WHERE id = ?",
                                   &up)
                        && sql_bind(&up, 1, SQL_SV(sv_from_cstr(je)))
                        && sql_bind(&up, 2, SQL_SV(sv_from_cstr(grn_id)))
                        && sql_final_step(&up)) {
                        /* linked */
                    }
                    sql_finalize(&up);
                }
            }
            sql_finalize(&st);
        }
    }

    // ---- 5. PO status: fully received, or still partial -----------------
    if (!fail) {
        long long open_lines = -1;
        {
            sql_stmt st = {0};
            if (sql_prepare(db,
                    "SELECT COUNT(*) FROM purchase_order_items "
                    "WHERE po_id = ? AND "
                    "received_qty_milli < ordered_qty_milli", &st)
                && sql_bind(&st, 1, SQL_SV(idv))
                && sql_step(&st) == SQL_ROW) {
                open_lines = sql_col_int64(&st, 0);
            }
            sql_finalize(&st);
        }
        if (open_lines < 0) {
            fail = true;
            snprintf(fmsg, sizeof fmsg,
                     "Could not recompute the purchase order status.");
        } else {
            const char *new_status = open_lines == 0 ? "RECEIVED"
                                                     : "PARTIAL_RECEIVED";
            sql_stmt st = {0};
            bool ok = sql_prepare(db,
                        "UPDATE purchase_orders SET status = ? "
                        "WHERE id = ?", &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(new_status)))
                && sql_bind(&st, 2, SQL_SV(idv))
                && sql_final_step(&st);
            sql_finalize(&st);
            if (!ok) {
                fail = true;
                snprintf(fmsg, sizeof fmsg,
                         "Could not update the purchase order status.");
            }
        }
    }

    if (fail) {
        sql_txn_rollback(db);
        db_release(db);
        receive_msg_page(sc, 400, fmsg);
        return;
    }
    if (!sql_txn_commit(db)) {
        sql_txn_rollback(db);
        db_release(db);
        serve_error(sc, 500);
        return;
    }
    db_release(db);

    http_render_redirect(sc, 303,
        temp_sprintf("/pos/receive?po=%.*s", (int) idv.count, idv.data));
}
