#include "stock_csv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "third_party/nob/nob.h"
#include "src/auth/auth.h"
#include "src/db/db.h"
#include "src/layout/footer.h"
#include "src/layout/header.h"
#include "src/pos/stock_flow.h"
#include "src/http/utils.h"

// =========================================================================
// CSV in/out for /pos/stocks (wiki/finance.md 4.1). Export pins its
// column set; import validates every line first (line-numbered rejects),
// then applies the clean rows in ONE transaction through stock_move() so
// a mid-batch failure rolls the whole batch back. Design notes live in
// stock_csv.h.
// =========================================================================

const char *POS_STOCKS_TOOLBAR =
    "<div class=\"mb-3 flex flex-wrap items-center gap-2 text-sm\">"
      "<a href=\"/pos/stocks/export.csv\" "
         "class=\"px-2 py-1.5 font-medium bg-blue text-onbase\">"
         "Export CSV</a>"
      "<form method=\"GET\" action=\"/pos/stocks/movements.csv\" "
            "class=\"flex items-center gap-2\">"
        "<input type=\"date\" name=\"from\" "
               "class=\"px-2 py-1.5 border border-gray-300 "
               "dark:border-gray-600 bg-white dark:bg-gray-800 "
               "text-gray-800 dark:text-white\">"
        "<span class=\"text-subtext0\">to</span>"
        "<input type=\"date\" name=\"to\" "
               "class=\"px-2 py-1.5 border border-gray-300 "
               "dark:border-gray-600 bg-white dark:bg-gray-800 "
               "text-gray-800 dark:text-white\">"
        "<button type=\"submit\" "
                "class=\"px-2 py-1.5 font-medium text-subtext0 "
                "hover:text-text hover:bg-surface0\">"
                "Export movements</button>"
      "</form>"
      "<form method=\"POST\" action=\"/pos/stocks/import\" "
            "enctype=\"multipart/form-data\" class=\"flex items-center gap-2\">"
        "<input type=\"file\" name=\"csv\" accept=\".csv,text/csv\" required "
               "class=\"text-xs\">"
        "<button type=\"submit\" "
                "class=\"px-2 py-1.5 font-medium bg-blue text-onbase\">"
                "Import CSV</button>"
      "</form>"
    "</div>";

// -- CSV writer ----------------------------------------------------------

// RFC4180 quoting: wrap when the value carries a comma, quote or newline.
static void csv_field(String_Builder *sb, const char *s) {
    bool needs = false;
    for (const char *p = s; *p; ++p) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') {
            needs = true;
            break;
        }
    }
    // NOT sb_append_cstr(sb, s): that macro declares its own
    // `const char *s = (cstr)`, which would shadow this parameter and
    // self-initialize with garbage (strlen of an uninit pointer -> SIGSEGV
    // on the very first row). sb_append_buf declares nothing.
    if (!needs) { sb_append_buf(sb, s, strlen(s)); return; }
    sb_append_buf(sb, "\"", 1);
    for (const char *p = s; *p; ++p) {
        if (*p == '"') sb_append_buf(sb, "\"\"", 2);
        else           sb_append_buf(sb, p, 1);
    }
    sb_append_buf(sb, "\"", 1);
}

void serve_pos_stocks_export_csv(Serve_Context *sc) {
    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    String_Builder sb = {0};
    // Pinned column set (wiki/finance.md 4.1 + 4.5): tests assert this
    // header verbatim. fifo_value_khr = the org+product cost lots still
    // on hand, (qty_remaining x unit_cost) rounded to whole riels.
    sb_append_cstr(&sb,
        "org_unit_id,sku,name,variant_id,quantity_milli,"
        "min_threshold_milli,max_threshold_milli,fifo_value_khr\r\n");

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "SELECT s.org_unit_id, p.sku, p.name, COALESCE(v.sku, ''), "
                   "s.quantity_milli, s.min_threshold_milli, "
                   "s.max_threshold_milli, "
                   "(SELECT COALESCE(SUM((l.qty_remaining_milli * "
                    "l.unit_cost_khr + 500) / 1000), 0) "
                    "FROM stock_cost_lots l "
                    "WHERE l.org_unit_id = s.org_unit_id "
                      "AND l.product_id = s.product_id) "
            "FROM inventory_stocks s "
            "JOIN products p ON p.id = s.product_id "
            "LEFT JOIN product_variants v ON v.id = s.variant_id "
            "WHERE s.deleted_at IS NULL "
            "ORDER BY p.sku, s.variant_id;",
        [SQL_MYSQL] =
            "SELECT s.org_unit_id, p.sku, p.name, COALESCE(v.sku, ''), "
                   "s.quantity_milli, s.min_threshold_milli, "
                   "s.max_threshold_milli, "
                   "(SELECT COALESCE(SUM((l.qty_remaining_milli * "
                    "l.unit_cost_khr + 500) DIV 1000), 0) "
                    "FROM stock_cost_lots l "
                    "WHERE l.org_unit_id = s.org_unit_id "
                      "AND l.product_id = s.product_id) "
            "FROM inventory_stocks s "
            "JOIN products p ON p.id = s.product_id "
            "LEFT JOIN product_variants v ON v.id = s.variant_id "
            "WHERE s.deleted_at IS NULL "
            "ORDER BY p.sku, s.variant_id;",
        [SQL_POSTGRES] =
            "SELECT s.org_unit_id, p.sku, p.name, COALESCE(v.sku, ''), "
                   "s.quantity_milli, s.min_threshold_milli, "
                   "s.max_threshold_milli, "
                   "(SELECT COALESCE(SUM((l.qty_remaining_milli * "
                    "l.unit_cost_khr + 500) / 1000), 0) "
                    "FROM stock_cost_lots l "
                    "WHERE l.org_unit_id = s.org_unit_id "
                      "AND l.product_id = s.product_id) "
            "FROM inventory_stocks s "
            "JOIN products p ON p.id = s.product_id "
            "LEFT JOIN product_variants v ON v.id = s.variant_id "
            "WHERE s.deleted_at IS NULL "
            "ORDER BY p.sku, s.variant_id;",
    };
    sql_stmt st = {0};
    bool stepped_ok = false;
    if (sql_prepare(db, q[db->lang], &st)) {
        int rc;
        stepped_ok = true;
        while ((rc = sql_step(&st)) == SQL_ROW) {
            // Copy each column before the next step: sqlite column text
            // dies with the step/finalize (the dangling-pointer lesson
            // from sale.c), so the line is composed right here.
            char org[40], sku[80], name[256], variant[80];
            char qty[32], mn[32], mx[32], val[32];
            const char *v;
            snprintf(org, sizeof org, "%s",
                     (v = sql_col_text(&st, 0)) ? v : "");
            snprintf(sku, sizeof sku, "%s", (v = sql_col_text(&st, 1)) ? v : "");
            snprintf(name, sizeof name, "%s",
                     (v = sql_col_text(&st, 2)) ? v : "");
            snprintf(variant, sizeof variant, "%s",
                     (v = sql_col_text(&st, 3)) ? v : "");
            snprintf(qty, sizeof qty, "%s",
                     (v = sql_col_text(&st, 4)) ? v : "");
            snprintf(mn, sizeof mn, "%s",
                     (v = sql_col_text(&st, 5)) ? v : "");
            snprintf(mx, sizeof mx, "%s",
                     (v = sql_col_text(&st, 6)) ? v : "");
            snprintf(val, sizeof val, "%s",
                     (v = sql_col_text(&st, 7)) ? v : "");
            csv_field(&sb, org);   sb_append_buf(&sb, ",", 1);
            csv_field(&sb, sku);   sb_append_buf(&sb, ",", 1);
            csv_field(&sb, name);  sb_append_buf(&sb, ",", 1);
            csv_field(&sb, variant); sb_append_buf(&sb, ",", 1);
            csv_field(&sb, qty);   sb_append_buf(&sb, ",", 1);
            csv_field(&sb, mn);    sb_append_buf(&sb, ",", 1);
            csv_field(&sb, mx);    sb_append_buf(&sb, ",", 1);
            csv_field(&sb, val);   sb_append_buf(&sb, "\r\n", 2);
        }
        if (rc != SQL_DONE) stepped_ok = false;
    } else {
        sql_finalize(&st);
        db_close(db);
        sb_free(sb);
        serve_error(sc, 500);
        return;
    }
    sql_finalize(&st);
    db_close(db);
    if (!stepped_ok) {
        sb_free(sb);
        serve_error(sc, 500);
        return;
    }

    http_render_response_attachment(sc, "text/csv; charset=utf-8",
                                    "stocks.csv", sb_to_sv(sb));
    sb_free(sb);
}

void serve_pos_stocks_movements_csv(Serve_Context *sc) {
    String_View from = {0}, to = {0};
    form_find(sc->query_string, "from", &from);
    form_find(sc->query_string, "to", &to);
    // A date range is YYYY-MM-DD on both ends; anything else is a typo,
    // not a silent ignore.
    if ((from.count && from.count != 10) || (to.count && to.count != 10)) {
        serve_error(sc, 400);
        return;
    }

    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    String_Builder sql = {0};
    sb_append_cstr(&sql,
        "SELECT l.created_at, l.stock_id, p.sku, l.reference_type, "
               "COALESCE(l.reference_id, ''), l.qty_change_milli, "
               "l.balance_after_milli, l.unit_cost_khr, l.total_cost_khr, "
               "l.created_by, COALESCE(l.note, '') "
        "FROM stock_ledger l "
        "JOIN inventory_stocks s ON s.id = l.stock_id "
        "JOIN products p ON p.id = s.product_id "
        "WHERE 1 = 1");
    if (from.count) sb_append_cstr(&sql,
        " AND substr(l.created_at, 1, 10) >= ?");
    if (to.count)   sb_append_cstr(&sql,
        " AND substr(l.created_at, 1, 10) <= ?");
    sb_append_cstr(&sql, " ORDER BY l.created_at, l.id;");

    String_Builder sb = {0};
    sb_append_cstr(&sb,
        "created_at,stock_id,sku,reference_type,reference_id,"
        "qty_change_milli,balance_after_milli,unit_cost_khr,"
        "total_cost_khr,created_by,note\r\n");

    sql_stmt st = {0};
    bool ok = sql_prepare(db, sql.items, &st);
    int bi = 0;
    if (ok && from.count) ok = sql_bind(&st, ++bi, SQL_SV(from));
    if (ok && to.count)   ok = sql_bind(&st, ++bi, SQL_SV(to));
    int rc = SQL_ERROR;
    if (ok) {
        while ((rc = sql_step(&st)) == SQL_ROW) {
            char created[32], stock[40], sku[80], rtype[32], rid[40];
            char change[32], bal[32], unit[32], total[32], who[40], note[256];
            const char *v;
            snprintf(created, sizeof created, "%s",
                     (v = sql_col_text(&st, 0)) ? v : "");
            snprintf(stock, sizeof stock, "%s",
                     (v = sql_col_text(&st, 1)) ? v : "");
            snprintf(sku, sizeof sku, "%s", (v = sql_col_text(&st, 2)) ? v : "");
            snprintf(rtype, sizeof rtype, "%s",
                     (v = sql_col_text(&st, 3)) ? v : "");
            snprintf(rid, sizeof rid, "%s", (v = sql_col_text(&st, 4)) ? v : "");
            snprintf(change, sizeof change, "%s",
                     (v = sql_col_text(&st, 5)) ? v : "");
            snprintf(bal, sizeof bal, "%s",
                     (v = sql_col_text(&st, 6)) ? v : "");
            snprintf(unit, sizeof unit, "%s",
                     (v = sql_col_text(&st, 7)) ? v : "");
            snprintf(total, sizeof total, "%s",
                     (v = sql_col_text(&st, 8)) ? v : "");
            snprintf(who, sizeof who, "%s", (v = sql_col_text(&st, 9)) ? v : "");
            snprintf(note, sizeof note, "%s",
                     (v = sql_col_text(&st, 10)) ? v : "");
            csv_field(&sb, created); sb_append_buf(&sb, ",", 1);
            csv_field(&sb, stock);   sb_append_buf(&sb, ",", 1);
            csv_field(&sb, sku);     sb_append_buf(&sb, ",", 1);
            csv_field(&sb, rtype);   sb_append_buf(&sb, ",", 1);
            csv_field(&sb, rid);     sb_append_buf(&sb, ",", 1);
            csv_field(&sb, change);  sb_append_buf(&sb, ",", 1);
            csv_field(&sb, bal);     sb_append_buf(&sb, ",", 1);
            csv_field(&sb, unit);    sb_append_buf(&sb, ",", 1);
            csv_field(&sb, total);   sb_append_buf(&sb, ",", 1);
            csv_field(&sb, who);     sb_append_buf(&sb, ",", 1);
            csv_field(&sb, note);    sb_append_buf(&sb, "\r\n", 2);
        }
    }
    bool stepped_ok = ok && rc == SQL_DONE;
    sql_finalize(&st);
    sb_free(sql);
    db_close(db);
    if (!stepped_ok) {
        sb_free(sb);
        serve_error(sc, 500);
        return;
    }

    http_render_response_attachment(sc, "text/csv; charset=utf-8",
                                    "stock_movements.csv", sb_to_sv(sb));
    sb_free(sb);
}

// -- CSV reader ----------------------------------------------------------

#define CSV_MAX_COLS    12
#define CSV_MAX_FIELD   256
#define CSV_MAX_ROWS    1024
#define CSV_MAX_ERRORS  128
#define COL_NONE        ((size_t) -1)

typedef struct {
    size_t line;
    char   msg[192];
} Csv_Reject;

typedef struct {
    size_t    line;
    char      stock_id[40];
    long long have;   // live quantity_milli at validation time
    long long want;   // target quantity_milli from the file
} Csv_Row;

// RFC4180-lite: quoted fields with "" as an escaped quote. Newlines
// inside quotes are NOT supported - the importer works line by line, so
// an unbalanced quote fails that line's validation instead of shifting
// every later line number. Returns the field count (a line with k commas
// has k+1 fields; an empty line counts as one empty field).
static size_t csv_split_line(String_View line,
                             char out[][CSV_MAX_FIELD], size_t max,
                             bool *overflow)
{
    size_t n = 0, i = 0;
    bool in_quote = false;
    *overflow = false;
    while (i < line.count) {
        char c = line.data[i];
        if (in_quote) {
            if (c == '"') {
                if (i + 1 < line.count && line.data[i + 1] == '"') {
                    if (n < max && strlen(out[n]) + 1 < CSV_MAX_FIELD)
                        strcat(out[n], "\"");
                    i += 2;
                    continue;
                }
                in_quote = false;
                ++i;
                continue;
            }
            if (n < max && strlen(out[n]) + 1 < CSV_MAX_FIELD)
                strncat(out[n], &c, 1);
            else if (n < max) *overflow = true;
            ++i;
            continue;
        }
        if (c == '"' && strlen(out[n]) == 0) { // quote opens only a fresh field
            in_quote = true;
            ++i;
            continue;
        }
        if (c == ',') {
            if (n + 1 >= max) { *overflow = true; return n + 1; }
            ++n;
            ++i;
            continue;
        }
        if (n < max && strlen(out[n]) + 1 < CSV_MAX_FIELD)
            strncat(out[n], &c, 1);
        else if (n < max) *overflow = true;
        ++i;
    }
    return n + 1;
}

// Strict integer: optional sign, digits only, no decimals (milli-units
// are integers; "1.5" is a reject, not a truncation).
static bool csv_parse_ll(const char *s, long long *out) {
    while (*s == ' ' || *s == '\t') ++s;
    bool neg = false;
    if (*s == '-' || *s == '+') { neg = *s == '-'; ++s; }
    if (!*s) return false;
    long long v = 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return false;
        v = v * 10 + (*s - '0');
        if (v > 4000000000000LL) return false;
    }
    *out = neg ? -v : v;
    return true;
}

static void csv_reject(Csv_Reject *errs, size_t *nerr, size_t line,
                       const char *fmt, ...) {
    if (*nerr >= CSV_MAX_ERRORS) return;
    Csv_Reject *r = &errs[(*nerr)++];
    r->line = line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->msg, sizeof r->msg, fmt, ap);
    va_end(ap);
}

// Result page: banner + summary + the line-numbered reject table.
static void csv_result_page(Serve_Context *sc, int status,
                            int applied, int unchanged, size_t rejected,
                            const char *fatal,
                            const Csv_Reject *errs, size_t nerr)
{
    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Import stock CSV", "/pos/stocks");

    if (fatal) {
        sb_append_cstr(sb,
            "<div class=\"mb-3 px-3 py-2 bg-red text-onbase "
            "text-sm font-semibold\">");
        sb_append_html_escaped(sb, fatal);
        sb_append_cstr(sb, "</div>");
    }
    sb_append_cstr(sb, "<div class=\"mb-3 text-sm\">");
    sb_appendf(sb,
        "Applied %d row(s), %d unchanged, %zu rejected.",
        applied, unchanged, rejected);
    if (applied > 0 && !fatal) {
        sb_append_cstr(sb,
            " Quantities moved through the stock funnel "
            "(ledger row per movement).");
    }
    sb_append_cstr(sb, "</div>");

    if (nerr > 0) {
        sb_append_cstr(sb,
            "<table class=\"mb-3 text-sm border border-gray-200 "
            "dark:border-gray-700\">"
            "<thead><tr>"
            "<th class=\"px-2 py-1 text-left\">Line</th>"
            "<th class=\"px-2 py-1 text-left\">Reason</th>"
            "</tr></thead><tbody>");
        for (size_t i = 0; i < nerr; ++i) {
            sb_appendf(sb, "<tr data-csv-reject=\"%zu\">",
                       errs[i].line);
            sb_append_cstr(sb, "<td class=\"px-2 py-1\">");
            sb_appendf(sb, "%zu", errs[i].line);
            sb_append_cstr(sb, "</td><td class=\"px-2 py-1\">");
            sb_append_html_escaped(sb, errs[i].msg);
            sb_append_cstr(sb, "</td></tr>");
        }
        sb_append_cstr(sb, "</tbody></table>");
    }

    sb_append_cstr(sb,
        "<a href=\"/pos/stocks\" class=\"underline text-sm\">"
        "Back to stocks</a>");
    render_page_footer(sb);
    http_render_response(sc, status, "text/html", sb_to_sv(*sb));
}

void serve_pos_stocks_import(Serve_Context *sc) {
    String_View req = sb_to_sv(sc->request);
    String_View body = sb_to_sv(sc->body);
    Form_Field field = {0};
    if (!form_get(req, body, "csv", &field)
        || (field.kind == FIELD_FILE_EMPTY)
        || field.value.count == 0) {
        csv_result_page(sc, 400, 0, 0, 0,
                        "No CSV supplied - choose a file (field `csv`).",
                        NULL, 0);
        return;
    }
    String_View content = field.value;

    // UTF-8 BOM (Excel loves them) must not become part of "org_unit_id".
    if (content.count >= 3
        && (unsigned char) content.data[0] == 0xEF
        && (unsigned char) content.data[1] == 0xBB
        && (unsigned char) content.data[2] == 0xBF) {
        content = sv_from_parts(content.data + 3, content.count - 3);
    }

    char fields[CSV_MAX_COLS][CSV_MAX_FIELD];
    bool overflow = false;

    // ---- header (physical line 1) --------------------------------------
    String_View rest = content;
    String_View hline = sv_chop_by_delim(&rest, '\n');
    if (hline.count && hline.data[hline.count - 1] == '\r') hline.count--;
    memset(fields, 0, sizeof fields);
    size_t hn = csv_split_line(hline, fields, CSV_MAX_COLS, &overflow);
    size_t col_sku = COL_NONE, col_qty = COL_NONE;
    size_t col_org = COL_NONE, col_var = COL_NONE;
    for (size_t i = 0; i < hn && i < CSV_MAX_COLS; ++i) {
        char *h = fields[i];
        // trim spaces around the header token
        char *e = h + strlen(h);
        while (e > h && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
        char *b = h;
        while (*b == ' ' || *b == '\t') ++b;
        if (!strcmp(b, "sku")) col_sku = i;
        else if (!strcmp(b, "quantity_milli")) col_qty = i;
        else if (!strcmp(b, "org_unit_id"))    col_org = i;
        else if (!strcmp(b, "variant_id"))     col_var = i;
    }
    if (col_sku == COL_NONE || col_qty == COL_NONE) {
        csv_result_page(sc, 400, 0, 0, 0,
                        "Invalid header: a CSV needs at least the columns "
                        "'sku' and 'quantity_milli' (optional: "
                        "'org_unit_id', 'variant_id').", NULL, 0);
        return;
    }

    const Auth_User *au = auth_current_user();
    const char *session_org =
        (au && au->org_unit_id && au->org_unit_id[0]) ? au->org_unit_id : "";

    Csv_Reject errs[CSV_MAX_ERRORS];
    size_t nerr = 0;
    Csv_Row rows[CSV_MAX_ROWS];
    size_t nrows = 0;

    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    // ---- validate every data line before anything is written -----------
    size_t line_no = 1;
    while (rest.count > 0) {
        String_View ln = sv_chop_by_delim(&rest, '\n');
        ++line_no;
        if (ln.count && ln.data[ln.count - 1] == '\r') ln.count--;
        // blank line: skipped, but it still owns its line number
        bool blank = true;
        for (size_t i = 0; i < ln.count; ++i) {
            if (ln.data[i] != ' ' && ln.data[i] != '\t') { blank = false; break; }
        }
        if (blank) continue;

        memset(fields, 0, sizeof fields);
        overflow = false;
        size_t n = csv_split_line(ln, fields, CSV_MAX_COLS, &overflow);
        if (overflow) {
            csv_reject(errs, &nerr, line_no,
                       "row is too wide or a field exceeds %d bytes",
                       CSV_MAX_FIELD - 1);
            continue;
        }
        if (n != hn) {
            csv_reject(errs, &nerr, line_no,
                       "expected %zu columns, got %zu", hn, n);
            continue;
        }
        if (nrows >= CSV_MAX_ROWS) {
            db_close(db);
            csv_result_page(sc, 400, 0, 0, nerr,
                            "Too many rows (limit is 1024 per import).",
                            errs, nerr);
            return;
        }

        const char *sku = fields[col_sku];
        long long qty = 0;
        if (!csv_parse_ll(fields[col_qty], &qty)) {
            csv_reject(errs, &nerr, line_no,
                       "bad quantity '%s' (integer milli-units required)",
                       fields[col_qty]);
            continue;
        }
        if (qty <= 0) {
            csv_reject(errs, &nerr, line_no,
                       "quantity must be greater than zero (got %lld)", qty);
            continue;
        }

        // org: the row's own column, else the signed-in user's branch.
        // Sized to the field limit: no truncation of a long (malformed)
        // org id, which would silently retarget the row.
        char org[CSV_MAX_FIELD];
        if (col_org != COL_NONE && fields[col_org][0]) {
            snprintf(org, sizeof org, "%s", fields[col_org]);
        } else if (session_org[0]) {
            snprintf(org, sizeof org, "%s", session_org);
        } else {
            csv_reject(errs, &nerr, line_no,
                       "no org_unit_id in the row and none in the session");
            continue;
        }

        // sku -> product
        char prod[40] = {0};
        {
            static const char *const pq[SQL_LANG_COUNT] = {
                [SQL_SQLITE] = "SELECT id FROM products "
                               "WHERE sku = ? AND deleted_at IS NULL;",
                [SQL_MYSQL]  = "SELECT id FROM products "
                               "WHERE sku = ? AND deleted_at IS NULL;",
                [SQL_POSTGRES] = "SELECT id FROM products "
                               "WHERE sku = $1 AND deleted_at IS NULL;",
            };
            sql_stmt st = {0};
            if (sql_prepare(db, pq[db->lang], &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(sku)))
                && sql_step(&st) == SQL_ROW) {
                const char *v = sql_col_text(&st, 0);
                if (v) snprintf(prod, sizeof prod, "%s", v);
            }
            sql_finalize(&st);
        }
        if (!prod[0]) {
            csv_reject(errs, &nerr, line_no, "unknown SKU '%s'", sku);
            continue;
        }

        // product (+ optional variant) -> the one stock row
        char stock_id[40] = {0};
        long long have = 0;
        {
            char variant[CSV_MAX_FIELD] = {0};
            bool variant_given = col_var != COL_NONE;
            if (variant_given) snprintf(variant, sizeof variant, "%s",
                                        fields[col_var]);
            static const char *const with_var[SQL_LANG_COUNT] = {
                [SQL_SQLITE] =
                    "SELECT id, quantity_milli FROM inventory_stocks "
                    "WHERE org_unit_id = ? AND product_id = ? "
                      "AND variant_id IS ? AND deleted_at IS NULL;",
                [SQL_MYSQL] =
                    "SELECT id, quantity_milli FROM inventory_stocks "
                    "WHERE org_unit_id = ? AND product_id = ? "
                      "AND variant_id <=> ? AND deleted_at IS NULL;",
                [SQL_POSTGRES] =
                    "SELECT id, quantity_milli FROM inventory_stocks "
                    "WHERE org_unit_id = $1 AND product_id = $2 "
                      "AND variant_id IS NOT DISTINCT FROM $3 "
                      "AND deleted_at IS NULL;",
            };
            static const char *const any_var[SQL_LANG_COUNT] = {
                [SQL_SQLITE] =
                    "SELECT id, quantity_milli FROM inventory_stocks "
                    "WHERE org_unit_id = ? AND product_id = ? "
                      "AND deleted_at IS NULL;",
                [SQL_MYSQL] =
                    "SELECT id, quantity_milli FROM inventory_stocks "
                    "WHERE org_unit_id = ? AND product_id = ? "
                      "AND deleted_at IS NULL;",
                [SQL_POSTGRES] =
                    "SELECT id, quantity_milli FROM inventory_stocks "
                    "WHERE org_unit_id = $1 AND product_id = $2 "
                      "AND deleted_at IS NULL;",
            };
            sql_stmt st = {0};
            const char *qs = variant_given ? with_var[db->lang]
                                           : any_var[db->lang];
            bool bound = sql_prepare(db, qs, &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(org)))
                && sql_bind(&st, 2, SQL_SV(sv_from_cstr(prod)));
            if (bound && variant_given) {
                bound = sql_bind(&st, 3, variant[0]
                    ? SQL_SV(sv_from_cstr(variant)) : SQL_NIL());
            }
            size_t found = 0;
            if (bound) {
                while (sql_step(&st) == SQL_ROW && found < 2) {
                    const char *v = sql_col_text(&st, 0);
                    const char *w = sql_col_text(&st, 1);
                    if (found == 0) {
                        if (v) snprintf(stock_id, sizeof stock_id, "%s", v);
                        have = w ? atoll(w) : 0;
                    }
                    ++found;
                }
            }
            sql_finalize(&st);
            if (found == 0) {
                csv_reject(errs, &nerr, line_no,
                           variant_given
                           ? "no stock row for SKU '%s' (org %s, variant %s)"
                           : "no stock row for SKU '%s' (org %s)",
                           sku, org,
                           variant_given ? (variant[0] ? variant : "(none)")
                                         : "");
                continue;
            }
            if (found > 1) {
                csv_reject(errs, &nerr, line_no,
                           "SKU '%s' has several stock rows in %s - add a "
                           "variant_id column to disambiguate", sku, org);
                continue;
            }
        }

        // duplicate target within the file
        bool dup = false;
        size_t dup_line = 0;
        for (size_t i = 0; i < nrows; ++i) {
            if (!strcmp(rows[i].stock_id, stock_id)) {
                dup = true;
                dup_line = rows[i].line;
                break;
            }
        }
        if (dup) {
            csv_reject(errs, &nerr, line_no,
                       "duplicate row for SKU '%s' (already set at line %zu)",
                       sku, dup_line);
            continue;
        }

        rows[nrows].line = line_no;
        snprintf(rows[nrows].stock_id, sizeof rows[nrows].stock_id, "%s",
                 stock_id);
        rows[nrows].have = have;
        rows[nrows].want = qty;
        ++nrows;
    }

    if (nrows == 0 && nerr == 0) {
        db_close(db);
        csv_result_page(sc, 400, 0, 0, 0,
                        "The CSV has a header but no data rows.", NULL, 0);
        return;
    }

    // ---- apply the clean rows in ONE transaction ------------------------
    int applied = 0, unchanged = 0;
    const char *fatal = NULL;
    if (nrows > 0 && !sql_txn_begin(db)) {
        fatal = "could not start a transaction - nothing was applied.";
    }
    for (size_t i = 0; nrows > 0 && !fatal && i < nrows; ++i) {
        Csv_Row *r = &rows[i];
        if (r->want == r->have) { ++unchanged; continue; }
        char err[192] = {0};
        const char *note = temp_sprintf("CSV import line %zu", r->line);
        if (!stock_move(db, r->stock_id, r->want - r->have, "ADJUST",
                        NULL, 0, NULL, note, NULL, err, sizeof err)) {
            csv_reject(errs, &nerr, r->line, "apply failed: %s", err);
            sql_txn_rollback(db);
            fatal = "The batch failed part-way through and was rolled "
                    "back - no rows were applied.";
            applied = 0;
            unchanged = 0;
            break;
        }
        ++applied;
    }
    if (!fatal && nrows > 0 && !sql_txn_commit(db)) {
        sql_txn_rollback(db);
        fatal = "could not commit the batch - it was rolled back.";
        applied = 0;
        unchanged = 0;
    }
    db_close(db);

    // Nothing landed and something was rejected (or the batch died):
    // the report is an error page. Anything applied (or everything
    // unchanged) is a 200 with the reject table still attached.
    int status = (applied == 0 && unchanged == 0 && nerr > 0) ? 400 : 200;
    csv_result_page(sc, status, applied, unchanged, nerr, fatal, errs, nerr);
}
