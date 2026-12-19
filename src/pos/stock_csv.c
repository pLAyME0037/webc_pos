#include "stock_csv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "third_party/nob/nob.h"
#include "src/auth/auth.h"
#include "src/core/sha256.h"
#include "src/db/db.h"
#include "src/layout/footer.h"
#include "src/layout/header.h"
#include "src/pos/stock_flow.h"
#include "src/http/utils.h"

#include <time.h>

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
         "class=\"px-2 py-1.5 font-medium cat:bg-blue cat:text-gray-50\">"
         "Export CSV</a>"
      "<form method=\"GET\" action=\"/pos/stocks/movements.csv\" "
            "class=\"flex items-center gap-2\">"
        "<input type=\"date\" name=\"from\" "
               "class=\"px-2 py-1.5 border cat:border-gray-300 "
               " cat:bg-gray-50 "
               "cat:text-gray-700\">"
        "<span class=\"cat:text-gray-600\">to</span>"
        "<input type=\"date\" name=\"to\" "
               "class=\"px-2 py-1.5 border cat:border-gray-300 "
               " cat:bg-gray-50 "
               "cat:text-gray-700\">"
        "<button type=\"submit\" "
                "class=\"px-2 py-1.5 font-medium cat:text-gray-600 "
                "cat:hover:text-gray-700 cat:hover:bg-gray-300\">"
                "Export movements</button>"
      "</form>"
      "<form method=\"POST\" action=\"/pos/stocks/import\" "
            "enctype=\"multipart/form-data\" class=\"flex items-center gap-2\">"
        "<input type=\"file\" name=\"csv\" accept=\".csv,text/csv\" required "
               "class=\"text-xs\">"
        "<button type=\"submit\" "
                "class=\"px-2 py-1.5 font-medium cat:bg-blue cat:text-gray-50\">"
                "Import CSV</button>"
      "</form>"
      "<a href=\"/pos/stocks/provenance\" "
         "class=\"px-2 py-1.5 font-medium cat:text-gray-600 "
         "cat:hover:text-gray-700 cat:hover:bg-gray-300\">"
         "Audit trail</a>"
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

// -- provenance (0019_import_provenance, UI/UX drive Stage D) ------------

// Event id for the provenance tables: first 128 bits of
// sha256(kind | payload-hash | extra | time | counter) as 32 hex chars.
// The app binds this explicitly so no dialect needs last_insert_id()
// (MySQL's LAST_INSERT_ID() only fires on AUTO_INCREMENT, Postgres'
// lastval() needs a sequence). The digest is computed into a LOCAL
// full-size buffer and only the 32-char prefix is copied out: callers
// pass char[33] and sha256_hex() writes 65 bytes - one spill here
// already corrupted the adjacent file_sha256/file_text locals and broke
// the approve path.
static void prov_id(char *out /* [33] */, const char *kind,
                    const char *sha, const char *extra)
{
    static unsigned seq = 0;
    char seed[400], full[65];
    snprintf(seed, sizeof seed, "%s|%s|%s|%lld|%u", kind, sha,
             extra ? extra : "", (long long) time(NULL), ++seq);
    sha256_hex(seed, strlen(seed), full);
    memcpy(out, full, 32);
    out[32] = '\0';
}

// Append one immutable export_logs row for a served CSV: SHA-256 of the
// exact bytes, row count, user, timestamp. Best-effort by design - a
// failed log insert never breaks the download the user is waiting for
// (nob_log records it), and the row is never updated afterwards: the
// audit trail is append-only, like journal_lines.
static void export_log_insert(db_t *db, const char *kind,
                              const char *file_name, String_View body)
{
    const Auth_User *au = auth_current_user();
    if (!au || !au->id || !au->id[0]) return; // gated route: cannot happen

    char id[33], sha[65];
    sha256_hex(body.data, body.count, sha);
    prov_id(id, kind, sha, au->id);

    size_t rows = 0;
    for (size_t i = 0; i < body.count; ++i)
        if (body.data[i] == '\n') ++rows;
    if (rows) --rows; // drop the header line

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "INSERT INTO export_logs (id, kind, file_name, file_sha256, "
            "bytes, row_count, user_id) VALUES (?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL] =
            "INSERT INTO export_logs (id, kind, file_name, file_sha256, "
            "bytes, row_count, user_id) VALUES (?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] =
            "INSERT INTO export_logs (id, kind, file_name, file_sha256, "
            "bytes, row_count, user_id) VALUES ($1, $2, $3, $4, $5, $6, $7);",
    };
    sql_stmt st = {0};
    bool ok = sql_prepare(db, q[db->lang], &st)
              && sql_bind(&st, 1, SQL_SV(sv_from_cstr(id)))
              && sql_bind(&st, 2, SQL_SV(sv_from_cstr(kind)))
              && sql_bind(&st, 3, SQL_SV(sv_from_cstr(file_name)))
              && sql_bind(&st, 4, SQL_SV(sv_from_cstr(sha)))
              && sql_bind(&st, 5, SQL_I((long long) body.count))
              && sql_bind(&st, 6, SQL_I((long long) rows))
              && sql_bind(&st, 7, SQL_SV(sv_from_cstr(au->id)));
    if (ok) ok = sql_final_step(&st);
    sql_finalize(&st);
    if (!ok) {
        nob_log(NOB_ERROR, "export_logs insert failed (%s) - download "
                "still served", kind);
    }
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
    if (stepped_ok)
        export_log_insert(db, "stocks", "stocks.csv", sb_to_sv(sb));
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

    const char *cast_t = "TEXT";
    if (db->drv && db->drv->meta.cast_text_type) {
        cast_t = db->drv->meta.cast_text_type;
    }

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
    if (from.count) {
        sb_appendf(&sql, " AND substr(CAST(l.created_at AS %s), 1, 10) >= ?", cast_t);
    }
    if (to.count)   {
        sb_appendf(&sql, " AND substr(CAST(l.created_at AS %s), 1, 10) <= ?", cast_t);
    }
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
    if (stepped_ok)
        export_log_insert(db, "stock_movements", "stock_movements.csv",
                          sb_to_sv(sb));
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
    size_t n      = 0;
    size_t i      = 0;
    size_t flen   = 0;
    bool in_quote = false;
    *overflow     = false;
    while (i < line.count) {
        char c = line.data[i];
        if (in_quote) {
            if (c == '"') {
                if (i + 1 < line.count && line.data[i + 1] == '"') {
                    if (n < max && flen + 1 < CSV_MAX_FIELD) {
                        out[n][flen++] = '"';
                        out[n][flen] = '\0';
                    } else if (n < max) {
                        *overflow = true;
                    }
                    i += 2;
                    continue;
                }
                in_quote = false;
                ++i;
                continue;
            }
            if (n < max && flen + 1 < CSV_MAX_FIELD) {
                out[n][flen++] = c;
                out[n][flen] = '\0';
            } else if (n < max) {
                *overflow = true;
            }
            ++i;
            continue;
        }
        if (c == '"' && flen == 0) { // quote opens only a fresh field
            in_quote = true;
            ++i;
            continue;
        }
        if (c == ',') {
            if (n + 1 >= max) {
                *overflow = true;
                return n + 1;
            }
            ++n;
            flen = 0;
            ++i;
            continue;
        }
        if (n < max && flen + 1 < CSV_MAX_FIELD) {
            out[n][flen++] = c;
            out[n][flen] = '\0';
        } else if (n < max) {
            *overflow = true;
        }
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
            "<div class=\"mb-3 px-3 py-2 cat:bg-red cat:text-gray-50 "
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
            "<table class=\"mb-3 text-sm border cat:border-gray-300 "
            "\">"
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

// -- maker/checker staging (0019_import_provenance, UI/UX drive Stage D) --
//
// Import is a TWO-STEP batch now: the maker uploads and validates (nothing
// moves), a second user with SD.STOCK.ADJUST approves from the preview
// page, and only the approve path runs stock_move() - in one transaction
// that FIRST flips pending -> applied with the SoD guard (status='pending'
// AND maker_id <> checker_id in the WHERE) and THEN moves the quantities,
// so a raced double-approve matches 0 rows and rolls back instead of
// applying twice. The approve path re-validates the STORED payload in the
// maker's staging context: file_sha256 proves the bytes never changed,
// the live data may have. Export downloads append an immutable export_logs
// row (payload hash, user, timestamp) via export_log_insert() above.

typedef struct {
    Csv_Reject errs[CSV_MAX_ERRORS];
    size_t     nerr;
    Csv_Row    rows[CSV_MAX_ROWS];
    size_t     nrows;
} Csv_Check;

// Validate the whole file before anything is written. Returns NULL when
// the file has staged rows (ck->rows = clean, ck->errs = line-numbered
// rejects), or a static fatal message the caller renders as a 400.
// Never writes to the DB. `session_org` is the branch fallback for rows
// without org_unit_id - the approve path passes the STORED maker_org so
// both validations agree byte for byte.
static const char *csv_validate(db_t *db, String_View content,
                                const char *session_org, Csv_Check *ck)
{
    (void) db; // lookups below need the handle; kept for symmetry/readability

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
        return "Invalid header: a CSV needs at least the columns "
               "'sku' and 'quantity_milli' (optional: "
               "'org_unit_id', 'variant_id').";
    }

    Csv_Reject *errs  = ck->errs;
    size_t     *nerr  = &ck->nerr;
    Csv_Row    *rows  = ck->rows;
    size_t     *nrows = &ck->nrows;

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
            csv_reject(errs, nerr, line_no,
                       "row is too wide or a field exceeds %d bytes",
                       CSV_MAX_FIELD - 1);
            continue;
        }
        if (n != hn) {
            csv_reject(errs, nerr, line_no,
                       "expected %zu columns, got %zu", hn, n);
            continue;
        }
        if (*nrows >= CSV_MAX_ROWS) {
            return "Too many rows (limit is 1024 per import).";
        }

        const char *sku = fields[col_sku];
        long long qty = 0;
        if (!csv_parse_ll(fields[col_qty], &qty)) {
            csv_reject(errs, nerr, line_no,
                       "bad quantity '%s' (integer milli-units required)",
                       fields[col_qty]);
            continue;
        }
        if (qty <= 0) {
            csv_reject(errs, nerr, line_no,
                       "quantity must be greater than zero (got %lld)", qty);
            continue;
        }

        // org: the row's own column, else the signed-in user's branch.
        // Sized to the field limit: no truncation of a long (malformed)
        // org id, which would silently retarget the row.
        char org[CSV_MAX_FIELD];
        if (col_org != COL_NONE && fields[col_org][0]) {
            snprintf(org, sizeof org, "%s", fields[col_org]);
        } else if (session_org && session_org[0]) {
            snprintf(org, sizeof org, "%s", session_org);
        } else {
            csv_reject(errs, nerr, line_no,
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
            csv_reject(errs, nerr, line_no, "unknown SKU '%s'", sku);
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
                csv_reject(errs, nerr, line_no,
                           variant_given
                           ? "no stock row for SKU '%s' (org %s, variant %s)"
                           : "no stock row for SKU '%s' (org %s)",
                           sku, org,
                           variant_given ? (variant[0] ? variant : "(none)")
                                         : "");
                continue;
            }
            if (found > 1) {
                csv_reject(errs, nerr, line_no,
                           "SKU '%s' has several stock rows in %s - add a "
                           "variant_id column to disambiguate", sku, org);
                continue;
            }
        }

        // duplicate target within the file
        bool dup = false;
        size_t dup_line = 0;
        for (size_t i = 0; i < *nrows; ++i) {
            if (!strcmp(rows[i].stock_id, stock_id)) {
                dup = true;
                dup_line = rows[i].line;
                break;
            }
        }
        if (dup) {
            csv_reject(errs, nerr, line_no,
                       "duplicate row for SKU '%s' (already set at line %zu)",
                       sku, dup_line);
            continue;
        }

        rows[*nrows].line = line_no;
        snprintf(rows[*nrows].stock_id, sizeof rows[*nrows].stock_id, "%s",
                 stock_id);
        rows[*nrows].have = have;
        rows[*nrows].want = qty;
        ++*nrows;
    }

    if (*nrows == 0 && *nerr == 0) {
        return "The CSV has a header but no data rows.";
    }
    return NULL;
}

// Apply the clean rows through stock_move() (the 4.1 funnel: quantity +
// ledger + lots + alert + journal). The CALLER owns the transaction: no
// begin/commit here, and on a mid-batch failure the caller's rollback
// reverts BOTH the moves and the pending -> applied status flip (which is
// why the approve path sets the status inside the same transaction).
// Returns a fatal message or NULL; apply-failure rejects land in
// ck->errs with their physical line number.
static const char *csv_apply_rows(db_t *db, Csv_Check *ck,
                                  int *applied, int *unchanged)
{
    *applied = 0;
    *unchanged = 0;
    const char *fatal = NULL;
    Csv_Row *rows  = ck->rows;
    size_t   nrows = ck->nrows;
    for (size_t i = 0; nrows > 0 && !fatal && i < nrows; ++i) {
        Csv_Row *r = &rows[i];
        if (r->want == r->have) { ++*unchanged; continue; }
        char err[192] = {0};
        const char *note = temp_sprintf("CSV import line %zu", r->line);
        if (!stock_move(db, r->stock_id, r->want - r->have, "ADJUST",
                        NULL, 0, NULL, note, NULL, err, sizeof err)) {
            csv_reject(ck->errs, &ck->nerr, r->line, "apply failed: %s", err);
            fatal = "The batch failed part-way through and was rolled "
                    "back - no rows were applied.";
            *applied = 0;
            *unchanged = 0;
            break;
        }
        ++*applied;
    }
    return fatal;
}

// POST /pos/stocks/import - the MAKER step: validate + stage. Nothing is
// written to stock; the payload, its SHA-256 and the line-numbered reject
// report freeze into import_batches (payload columns written ONCE), then
// the browser is redirected to the validation preview for a second user
// to approve. Hard validation failures still answer 400 with the reject
// table - a file that cannot clean-stage never becomes a batch.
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

    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    const Auth_User *au = auth_current_user();
    if (!au || !au->id || !au->id[0]) {
        db_close(db);
        serve_error(sc, 403);
        return;
    }
    const char *session_org =
        (au->org_unit_id && au->org_unit_id[0]) ? au->org_unit_id : "";

    Csv_Check ck = {0};
    const char *hard = csv_validate(db, field.value, session_org, &ck);
    if (hard || ck.nrows == 0) {
        db_close(db);
        csv_result_page(sc, 400, 0, 0, ck.nerr, hard, ck.errs, ck.nerr);
        return;
    }

    // ---- stage: payload + provenance columns written ONCE --------------
    String_Builder rep = {0}; // "line\treason" per reject: what the maker saw
    for (size_t i = 0; i < ck.nerr; ++i)
        sb_appendf(&rep, "%zu\t%s\n", ck.errs[i].line, ck.errs[i].msg);

    char id[33], sha[65];
    sha256_hex(field.value.data, field.value.count, sha);
    prov_id(id, "stocks", sha, au->id);

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "INSERT INTO import_batches (id, kind, file_name, file_sha256, "
            "file_bytes, file_text, maker_org, total_rows, clean_rows, "
            "reject_rows, reject_report, maker_id) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL] =
            "INSERT INTO import_batches (id, kind, file_name, file_sha256, "
            "file_bytes, file_text, maker_org, total_rows, clean_rows, "
            "reject_rows, reject_report, maker_id) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] =
            "INSERT INTO import_batches (id, kind, file_name, file_sha256, "
            "file_bytes, file_text, maker_org, total_rows, clean_rows, "
            "reject_rows, reject_report, maker_id) "
            "VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12);",
    };
    sql_stmt st = {0};
    bool ok = sql_prepare(db, q[db->lang], &st)
        && sql_bind(&st, 1, SQL_SV(sv_from_cstr(id)))
        && sql_bind(&st, 2, SQL_SV(sv_from_cstr("stocks")))
        && sql_bind(&st, 3, field.filename.count
            ? SQL_SV(field.filename) : SQL_NIL())
        && sql_bind(&st, 4, SQL_SV(sv_from_cstr(sha)))
        && sql_bind(&st, 5, SQL_I((long long) field.value.count))
        && sql_bind(&st, 6, SQL_SV(field.value))
        && sql_bind(&st, 7, session_org[0]
            ? SQL_SV(sv_from_cstr(session_org)) : SQL_NIL())
        && sql_bind(&st, 8, SQL_I((long long) (ck.nrows + ck.nerr)))
        && sql_bind(&st, 9, SQL_I((long long) ck.nrows))
        && sql_bind(&st, 10, SQL_I((long long) ck.nerr))
        && sql_bind(&st, 11, rep.count ? SQL_SV(sb_to_sv(rep)) : SQL_NIL())
        && sql_bind(&st, 12, SQL_SV(sv_from_cstr(au->id)));
    if (ok) ok = sql_final_step(&st);
    sql_finalize(&st);
    sb_free(rep);
    db_close(db);
    if (!ok) { serve_error(sc, 500); return; }

    http_render_redirect(sc, 302,
                         temp_sprintf("/pos/stocks/import?batch=%s", id));
}

// One batch row, fully loaded (preview + receipt share this; the approve/
// reject paths need the payload columns too). Returns false when the id
// is unknown. Text columns are temp_strdup'd - sqlite column text dies
// with sql_finalize (the sale.c dangling-pointer lesson).
typedef struct {
    char        id[40];
    char        kind[32];
    char        file_name[256];
    char        file_sha256[72];
    long long   file_bytes;
    long long   total_rows, clean_rows, reject_rows;
    char       *reject_report;   // temp_strdup (may be large)
    char        status[16];
    char        maker_id[64], maker_name[128], made_at[40];
    char        checker_id[64], checker_name[128], checked_at[40];
    char        applied_at[40];
    long long   applied_rows, unchanged_rows;   // -1 until applied
    char       *file_text;                      // temp_strdup, approve path
    char        maker_org[256];
} Import_Batch;

static bool batch_load(db_t *db, String_View id, Import_Batch *b) {
    memset(b, 0, sizeof *b);
    b->applied_rows = -1;
    b->unchanged_rows = -1;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "SELECT b.id, b.kind, COALESCE(b.file_name,''), b.file_sha256, "
                   "b.file_bytes, b.total_rows, b.clean_rows, b.reject_rows, "
                   "COALESCE(b.reject_report,''), b.status, b.maker_id, "
                   "u.name, b.made_at, COALESCE(b.checker_id,''), "
                   "COALESCE(c.name,''), COALESCE(b.checked_at,''), "
                   "COALESCE(b.applied_at,''), COALESCE(b.applied_rows,-1), "
                   "COALESCE(b.unchanged_rows,-1), COALESCE(b.file_text,''), "
                   "COALESCE(b.maker_org,'') "
            "FROM import_batches b "
            "JOIN users u ON u.id = b.maker_id "
            "LEFT JOIN users c ON c.id = b.checker_id "
            "WHERE b.id = ?;",
        [SQL_MYSQL] =
            "SELECT b.id, b.kind, COALESCE(b.file_name,''), b.file_sha256, "
                   "b.file_bytes, b.total_rows, b.clean_rows, b.reject_rows, "
                   "COALESCE(b.reject_report,''), b.status, b.maker_id, "
                   "u.name, b.made_at, COALESCE(b.checker_id,''), "
                   "COALESCE(c.name,''), COALESCE(b.checked_at,''), "
                   "COALESCE(b.applied_at,''), COALESCE(b.applied_rows,-1), "
                   "COALESCE(b.unchanged_rows,-1), COALESCE(b.file_text,''), "
                   "COALESCE(b.maker_org,'') "
            "FROM import_batches b "
            "JOIN users u ON u.id = b.maker_id "
            "LEFT JOIN users c ON c.id = b.checker_id "
            "WHERE b.id = ?;",
        [SQL_POSTGRES] =
            "SELECT b.id, b.kind, COALESCE(b.file_name,''), b.file_sha256, "
                   "b.file_bytes, b.total_rows, b.clean_rows, b.reject_rows, "
                   "COALESCE(b.reject_report,''), b.status, b.maker_id, "
                   "u.name, b.made_at, COALESCE(b.checker_id,''), "
                   "COALESCE(c.name,''), COALESCE(b.checked_at,''), "
                   "COALESCE(b.applied_at,''), COALESCE(b.applied_rows,-1), "
                   "COALESCE(b.unchanged_rows,-1), COALESCE(b.file_text,''), "
                   "COALESCE(b.maker_org,'') "
            "FROM import_batches b "
            "JOIN users u ON u.id = b.maker_id "
            "LEFT JOIN users c ON c.id = b.checker_id "
            "WHERE b.id = $1;",
    };
    sql_stmt st = {0};
    bool found = false;
    if (sql_prepare(db, q[db->lang], &st)
        && sql_bind(&st, 1, SQL_SV(id))
        && sql_step(&st) == SQL_ROW) {
        found = true;
        const char *v;
        snprintf(b->id, sizeof b->id, "%s",
                 (v = sql_col_text(&st, 0)) ? v : "");
        snprintf(b->kind, sizeof b->kind, "%s",
                 (v = sql_col_text(&st, 1)) ? v : "");
        snprintf(b->file_name, sizeof b->file_name, "%s",
                 (v = sql_col_text(&st, 2)) ? v : "");
        snprintf(b->file_sha256, sizeof b->file_sha256, "%s",
                 (v = sql_col_text(&st, 3)) ? v : "");
        b->file_bytes   = sql_col_int64(&st, 4);
        b->total_rows   = sql_col_int64(&st, 5);
        b->clean_rows   = sql_col_int64(&st, 6);
        b->reject_rows  = sql_col_int64(&st, 7);
        b->reject_report = temp_strdup((v = sql_col_text(&st, 8)) ? v : "");
        snprintf(b->status, sizeof b->status, "%s",
                 (v = sql_col_text(&st, 9)) ? v : "");
        snprintf(b->maker_id, sizeof b->maker_id, "%s",
                 (v = sql_col_text(&st, 10)) ? v : "");
        snprintf(b->maker_name, sizeof b->maker_name, "%s",
                 (v = sql_col_text(&st, 11)) ? v : "");
        snprintf(b->made_at, sizeof b->made_at, "%s",
                 (v = sql_col_text(&st, 12)) ? v : "");
        snprintf(b->checker_id, sizeof b->checker_id, "%s",
                 (v = sql_col_text(&st, 13)) ? v : "");
        snprintf(b->checker_name, sizeof b->checker_name, "%s",
                 (v = sql_col_text(&st, 14)) ? v : "");
        snprintf(b->checked_at, sizeof b->checked_at, "%s",
                 (v = sql_col_text(&st, 15)) ? v : "");
        snprintf(b->applied_at, sizeof b->applied_at, "%s",
                 (v = sql_col_text(&st, 16)) ? v : "");
        b->applied_rows    = sql_col_int64(&st, 17);
        b->unchanged_rows  = sql_col_int64(&st, 18);
        b->file_text = temp_strdup((v = sql_col_text(&st, 19)) ? v : "");
        snprintf(b->maker_org, sizeof b->maker_org, "%s",
                 (v = sql_col_text(&st, 20)) ? v : "");
    }
    sql_finalize(&st);
    return found;
}

// The SoD + lifecycle guard every checker step shares: a maker may never
// check their own batch (403), and only a pending batch may transition
// (400). `what` names the action for the message.
// The lifecycle + SoD guard every checker step shares: only a PENDING
// batch may transition (400 - the truthful answer when a maker retries a
// batch someone already processed), and a maker may never check their own
// batch (403 separation of duties; the guarded UPDATE enforces the same
// rule atomically). `what` names the action for the message.
static int batch_sod_check(const Import_Batch *b, const char *what) {
    if (strcmp(b->status, "pending")) return 400; // already processed
    const Auth_User *au = auth_current_user();
    if (!au || !au->id || !au->id[0]) return 403;
    if (!strcmp(au->id, b->maker_id)) return 403; // separation of duties
    (void) what;
    return 0;
}

// GET /pos/stocks/import?batch=<id> - the validation preview: frozen
// counts, the maker's reject report, and (for anyone but the maker) the
// approve/reject forms. This is where the checker signs off.
void serve_pos_stocks_import_batch(Serve_Context *sc) {
    String_View id = {0};
    if (!form_find(sc->query_string, "batch", &id) || id.count == 0) {
        serve_error(sc, 400);
        return;
    }
    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }
    Import_Batch b;
    bool found = batch_load(db, id, &b);
    db_close(db);
    if (!found) { serve_error(sc, 404); return; }

    const Auth_User *au = auth_current_user();
    bool mine = au && au->id && !strcmp(au->id, b.maker_id);
    bool pending = !strcmp(b.status, "pending");

    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Import batch", "/pos/stocks");

    sb_append_cstr(sb, "<h2 class=\"text-lg font-semibold mb-2\">"
                       "Stock CSV import batch</h2>");
    if (pending) {
        sb_append_cstr(sb,
            "<div class=\"mb-3 px-3 py-2 cat:bg-yellow cat:text-gray-50 text-sm "
            "font-semibold\">Staged - waiting for a checker.</div>");
    } else if (!strcmp(b.status, "applied")) {
        sb_appendf(sb,
            "<div class=\"mb-3 px-3 py-2 cat:bg-green cat:text-gray-50 text-sm "
            "font-semibold\">Applied by %s at %s.</div>",
            b.checker_name, b.applied_at);
    } else {
        sb_appendf(sb,
            "<div class=\"mb-3 px-3 py-2 cat:bg-red cat:text-gray-50 text-sm "
            "font-semibold\">Rejected by %s at %s - nothing was applied."
            "</div>",
            b.checker_name, b.checked_at);
    }

    sb_append_cstr(sb,
        "<table class=\"mb-3 text-sm border cat:border-gray-300 "
        "\"><tbody>");
    sb_append_cstr(sb, "<tr><th class=\"px-2 py-1 text-left\">File</th>"
                       "<td class=\"px-2 py-1\">");
    if (b.file_name[0]) sb_append_html_escaped(sb, b.file_name);
    else sb_append_cstr(sb, "(unnamed upload)");
    sb_append_cstr(sb, "</td></tr>");
    sb_append_cstr(sb, "<tr><th class=\"px-2 py-1 text-left\">SHA-256</th>"
                       "<td class=\"px-2 py-1 font-mono\">");
    sb_append_html_escaped(sb, b.file_sha256);
    sb_appendf(sb, "</td></tr><tr>"
                   "<th class=\"px-2 py-1 text-left\">Size</th>"
                   "<td class=\"px-2 py-1\">%lld bytes</td></tr>",
               b.file_bytes);
    sb_appendf(sb,
        "<tr><th class=\"px-2 py-1 text-left\">Rows</th>"
        "<td class=\"px-2 py-1\">%lld total &middot; %lld clean &middot; "
        "%lld rejected</td></tr>",
        b.total_rows, b.clean_rows, b.reject_rows);
    sb_append_cstr(sb, "<tr><th class=\"px-2 py-1 text-left\">Staged by</th>"
                       "<td class=\"px-2 py-1\">");
    sb_append_html_escaped(sb, b.maker_name);
    sb_appendf(sb, " &middot; %s</td></tr>", b.made_at);
    sb_append_cstr(sb, "<tr><th class=\"px-2 py-1 text-left\">Checked by</th>"
                       "<td class=\"px-2 py-1\">");
    if (b.checked_at[0]) {
        sb_append_html_escaped(sb, b.checker_name);
        sb_appendf(sb, " &middot; %s", b.checked_at);
    } else {
        sb_append_cstr(sb, "not yet checked");
    }
    sb_append_cstr(sb, "</td></tr>");
    if (b.applied_at[0]) {
        sb_appendf(sb,
            "<tr><th class=\"px-2 py-1 text-left\">Applied</th>"
            "<td class=\"px-2 py-1\">%s &middot; %lld applied, "
            "%lld unchanged</td></tr>",
            b.applied_at, b.applied_rows, b.unchanged_rows);
    }
    sb_append_cstr(sb, "</tbody></table>");

    if (b.reject_rows > 0 && b.reject_report && b.reject_report[0]) {
        sb_append_cstr(sb,
            "<table class=\"mb-3 text-sm border cat:border-gray-300 "
            "\">"
            "<thead><tr>"
            "<th class=\"px-2 py-1 text-left\">Line</th>"
            "<th class=\"px-2 py-1 text-left\">Reason</th>"
            "</tr></thead><tbody>");
        for (const char *p = b.reject_report; *p; ) {
            const char *nl = strchr(p, '\n');
            size_t len = nl ? (size_t) (nl - p) : strlen(p);
            const char *tab = memchr(p, '\t', len);
            sb_append_cstr(sb, "<tr data-csv-reject=\"");
            if (tab) sb_append_buf(sb, p, (size_t) (tab - p));
            sb_append_cstr(sb, "\"><td class=\"px-2 py-1\">");
            if (tab) sb_append_buf(sb, p, (size_t) (tab - p));
            sb_append_cstr(sb, "</td><td class=\"px-2 py-1\">");
            if (tab) {
                sb_append_html_escaped_buf(sb, tab + 1,
                                           len - (size_t) (tab + 1 - p));
            } else {
                sb_append_html_escaped_buf(sb, p, len);
            }
            sb_append_cstr(sb, "</td></tr>");
            p = nl ? nl + 1 : p + len;
        }
        sb_append_cstr(sb, "</tbody></table>");
    }

    if (pending && !mine) {
        sb_append_cstr(sb,
            "<div class=\"mb-3 flex items-center gap-2\">"
            "<form method=\"POST\" action=\"/pos/stocks/import/apply\">"
            "<input type=\"hidden\" name=\"batch\" value=\"");
        sb_append_html_escaped(sb, b.id);
        sb_append_cstr(sb,
            "\">"
            "<button type=\"submit\" "
                    "class=\"px-2 py-1.5 font-medium cat:bg-green cat:text-gray-50\">"
            "Approve &amp; apply</button></form>"
            "<form method=\"POST\" action=\"/pos/stocks/import/reject\">"
            "<input type=\"hidden\" name=\"batch\" value=\"");
        sb_append_html_escaped(sb, b.id);
        sb_append_cstr(sb,
            "\">"
            "<button type=\"submit\" "
                    "class=\"px-2 py-1.5 font-medium cat:bg-red cat:text-gray-50\">"
            "Reject</button></form></div>");
    } else if (pending) {
        sb_append_cstr(sb,
            "<div class=\"mb-3 text-sm cat:text-gray-600\">You staged this "
            "batch - a second user with stock permission must approve it "
            "(maker cannot check their own import).</div>");
    }
    if (!pending) {
        sb_appendf(sb,
            "<a href=\"/pos/stocks/import/receipt?batch=%s\" "
            "class=\"underline text-sm\">View signed receipt</a>",
            b.id);
    }
    sb_append_cstr(sb,
        "<a href=\"/pos/stocks\" class=\"underline text-sm\">"
        "Back to stocks</a>");

    render_page_footer(sb);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}

// POST /pos/stocks/import/apply - the CHECKER step. One transaction:
// flip pending -> applied with the atomic SoD guard FIRST (a raced
// double-approve matches 0 rows and rolls back), then move the quantities,
// then stamp the counts. Any failure rolls the WHOLE thing back - the
// batch stays pending and retryable.
void serve_pos_stocks_import_apply(Serve_Context *sc) {
    Form_Field field = {0};
    if (!form_get(sb_to_sv(sc->request), sb_to_sv(sc->body), "batch", &field)
        || field.value.count == 0) {
        csv_result_page(sc, 400, 0, 0, 0,
                        "Missing batch id (field `batch`).", NULL, 0);
        return;
    }
    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    Import_Batch b;
    if (!batch_load(db, field.value, &b)) {
        db_close(db);
        serve_error(sc, 404);
        return;
    }
    int denied = batch_sod_check(&b, "approve");
    if (denied) {
        db_close(db);
        csv_result_page(sc, denied, 0, 0, 0,
            denied == 403
            ? "Maker cannot approve their own import - separation of duties "
              "needs a second user (the owner role holds SD.STOCK.ADJUST "
              "too)."
            : "This batch is no longer pending - it was already processed.",
            NULL, 0);
        return;
    }

    // Re-validate the STORED payload in the maker's staging context: the
    // bytes are frozen (file_sha256), the live stock data may have moved.
    Csv_Check ck = {0};
    const char *hard = csv_validate(db, sv_from_cstr(b.file_text),
                                    b.maker_org, &ck);
    if (hard || ck.nrows == 0) {
        db_close(db);
        csv_result_page(sc, 400, 0, 0, ck.nerr,
                        hard ? hard
                             : "No clean rows left - the data changed "
                               "since this batch was staged.",
                        ck.errs, ck.nerr);
        return;
    }

    const Auth_User *au = auth_current_user();
    if (!sql_txn_begin(db)) {
        db_close(db);
        csv_result_page(sc, 500, 0, 0, 0,
                        "Could not start a transaction - nothing was "
                        "applied.", NULL, 0);
        return;
    }

    // 1. status flip FIRST, guarded atomically (SoD + pending in WHERE).
    static const char *const upd[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "UPDATE import_batches SET status = 'applied', checker_id = ?, "
            "checked_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now'), "
            "applied_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
            "WHERE id = ? AND status = 'pending' AND maker_id <> ?;",
        [SQL_MYSQL] =
            "UPDATE import_batches SET status = 'applied', checker_id = ?, "
            "checked_at = UTC_TIMESTAMP(3), applied_at = UTC_TIMESTAMP(3) "
            "WHERE id = ? AND status = 'pending' AND maker_id <> ?;",
        [SQL_POSTGRES] =
            "UPDATE import_batches SET status = 'applied', checker_id = $1, "
            "checked_at = CURRENT_TIMESTAMP, applied_at = CURRENT_TIMESTAMP "
            "WHERE id = $2 AND status = 'pending' AND maker_id <> $3;",
    };
    static const char *const verify_q[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "SELECT status, checker_id FROM import_batches WHERE id = ?;",
        [SQL_MYSQL] =
            "SELECT status, checker_id FROM import_batches WHERE id = ?;",
        [SQL_POSTGRES] =
            "SELECT status, checker_id FROM import_batches WHERE id = $1;",
    };
    sql_stmt st = {0};
    bool flipped = sql_prepare(db, upd[db->lang], &st)
        && sql_bind(&st, 1, SQL_SV(sv_from_cstr(au->id)))
        && sql_bind(&st, 2, SQL_SV(field.value))
        && sql_bind(&st, 3, SQL_SV(sv_from_cstr(au->id)))
        && sql_final_step(&st);
    sql_finalize(&st);
    bool owned = false;
    if (flipped && sql_prepare(db, verify_q[db->lang], &st)
        && sql_bind(&st, 1, SQL_SV(field.value))
        && sql_step(&st) == SQL_ROW) {
        const char *s = sql_col_text(&st, 0);
        const char *c = sql_col_text(&st, 1);
        owned = s && !strcmp(s, "applied") && c && !strcmp(c, au->id);
    }
    sql_finalize(&st);
    if (!flipped || !owned) {
        sql_txn_rollback(db);
        db_close(db);
        csv_result_page(sc, 400, 0, 0, 0,
                        "This batch was already processed by another "
                        "checker - nothing was applied twice.", NULL, 0);
        return;
    }

    // 2. move the quantities (caller-owned transaction).
    int applied = 0, unchanged = 0;
    const char *fatal = csv_apply_rows(db, &ck, &applied, &unchanged);
    if (fatal) {
        sql_txn_rollback(db); // reverts the status flip too: still pending
        db_close(db);
        csv_result_page(sc, 500, 0, 0, ck.nerr, fatal, ck.errs, ck.nerr);
        return;
    }

    // 3. stamp the counts (same transaction, we own the row now).
    static const char *const cnt[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "UPDATE import_batches SET applied_rows = ?, "
            "unchanged_rows = ? WHERE id = ?;",
        [SQL_MYSQL] =
            "UPDATE import_batches SET applied_rows = ?, "
            "unchanged_rows = ? WHERE id = ?;",
        [SQL_POSTGRES] =
            "UPDATE import_batches SET applied_rows = $1, "
            "unchanged_rows = $2 WHERE id = $3;",
    };
    bool counted = sql_prepare(db, cnt[db->lang], &st)
        && sql_bind(&st, 1, SQL_I(applied))
        && sql_bind(&st, 2, SQL_I(unchanged))
        && sql_bind(&st, 3, SQL_SV(field.value))
        && sql_final_step(&st);
    sql_finalize(&st);
    if (!counted || !sql_txn_commit(db)) {
        sql_txn_rollback(db);
        db_close(db);
        csv_result_page(sc, 500, 0, 0, 0,
                        "Could not commit the batch - it was rolled back.",
                        NULL, 0);
        return;
    }
    db_close(db);

    http_render_redirect(sc, 302,
                         temp_sprintf("/pos/stocks/import/receipt?batch=%s",
                                      b.id));
}

// POST /pos/stocks/import/reject - the checker declines the batch. Single
// guarded UPDATE (atomic SoD transition), then back to the receipt which
// records the rejection with both signatures.
void serve_pos_stocks_import_reject(Serve_Context *sc) {
    Form_Field field = {0};
    if (!form_get(sb_to_sv(sc->request), sb_to_sv(sc->body), "batch", &field)
        || field.value.count == 0) {
        csv_result_page(sc, 400, 0, 0, 0,
                        "Missing batch id (field `batch`).", NULL, 0);
        return;
    }
    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    Import_Batch b;
    if (!batch_load(db, field.value, &b)) {
        db_close(db);
        serve_error(sc, 404);
        return;
    }
    int denied = batch_sod_check(&b, "reject");
    if (denied) {
        db_close(db);
        csv_result_page(sc, denied, 0, 0, 0,
            denied == 403
            ? "Maker cannot reject their own import - separation of duties "
              "needs a second user."
            : "This batch is no longer pending - it was already processed.",
            NULL, 0);
        return;
    }

    const Auth_User *au = auth_current_user();
    static const char *const upd[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "UPDATE import_batches SET status = 'rejected', checker_id = ?, "
            "checked_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
            "WHERE id = ? AND status = 'pending' AND maker_id <> ?;",
        [SQL_MYSQL] =
            "UPDATE import_batches SET status = 'rejected', checker_id = ?, "
            "checked_at = UTC_TIMESTAMP(3) "
            "WHERE id = ? AND status = 'pending' AND maker_id <> ?;",
        [SQL_POSTGRES] =
            "UPDATE import_batches SET status = 'rejected', checker_id = $1, "
            "checked_at = CURRENT_TIMESTAMP "
            "WHERE id = $2 AND status = 'pending' AND maker_id <> $3;",
    };
    sql_stmt st = {0};
    bool ok = sql_prepare(db, upd[db->lang], &st)
        && sql_bind(&st, 1, SQL_SV(sv_from_cstr(au->id)))
        && sql_bind(&st, 2, SQL_SV(field.value))
        && sql_bind(&st, 3, SQL_SV(sv_from_cstr(au->id)))
        && sql_final_step(&st);
    sql_finalize(&st);

    // Guarded WHERE matched 0 rows -> someone else transitioned it first.
    static const char *const verify_q[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "SELECT status, checker_id FROM import_batches WHERE id = ?;",
        [SQL_MYSQL] =
            "SELECT status, checker_id FROM import_batches WHERE id = ?;",
        [SQL_POSTGRES] =
            "SELECT status, checker_id FROM import_batches WHERE id = $1;",
    };
    bool owned = false;
    if (ok && sql_prepare(db, verify_q[db->lang], &st)
        && sql_bind(&st, 1, SQL_SV(field.value))
        && sql_step(&st) == SQL_ROW) {
        const char *s = sql_col_text(&st, 0);
        const char *c = sql_col_text(&st, 1);
        owned = s && !strcmp(s, "rejected") && c && !strcmp(c, au->id);
    }
    sql_finalize(&st);
    db_close(db);
    if (!owned) {
        csv_result_page(sc, 400, 0, 0, 0,
                        "This batch was already processed by another "
                        "checker.", NULL, 0);
        return;
    }

    http_render_redirect(sc, 302,
                         temp_sprintf("/pos/stocks/import/receipt?batch=%s",
                                      b.id));
}

// GET /pos/stocks/import/receipt?batch=<id> - the signed receipt. Standalone
// print-first document (no site chrome): maker + checker signature blocks,
// the payload SHA-256 that pins the approved bytes, and a receipt hash over
// (batch id | payload hash | both parties | timestamps | status). Renders
// for any status - pending shows "awaiting signature" - so the audit trail
// always has a printable record.
void serve_pos_stocks_import_receipt(Serve_Context *sc) {
    String_View id = {0};
    if (!form_find(sc->query_string, "batch", &id) || id.count == 0) {
        serve_error(sc, 400);
        return;
    }
    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }
    Import_Batch b;
    bool found = batch_load(db, id, &b);
    db_close(db);
    if (!found) { serve_error(sc, 404); return; }

    // Receipt hash: canonical string over the immutable columns.
    char canon[512];
    snprintf(canon, sizeof canon, "%s|%s|%s|%s|%s|%s|%s|%lld|%s",
             b.id, b.file_sha256, b.maker_id, b.made_at,
             b.checker_id, b.checked_at, b.applied_at,
             b.applied_rows, b.status);
    char rhash[65];
    sha256_hex(canon, strlen(canon), rhash);

    String_Builder *sb = &sc->body;
    sb->count = 0;
    sb_append_cstr(sb,
        "<!doctype html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, "
        "initial-scale=1\">\n<title>CSV import receipt</title>\n<style>\n"
        "body{font-family:system-ui,-apple-system,\"Segoe UI\",sans-serif;"
        "color:#111;background:#fff;margin:0;padding:32px;}\n"
        ".doc{max-width:760px;margin:0 auto;}\n"
        "h1{font-size:22px;margin:0 0 4px;}\n"
        ".sub{color:#555;font-size:13px;margin-bottom:16px;}\n"
        ".badge{display:inline-block;padding:2px 10px;border-radius:999px;"
        "font-size:12px;font-weight:600;color:#fff;background:#666;}\n"
        ".badge.applied{background:#15803d;}\n"
        ".badge.rejected{background:#b91c1c;}\n"
        ".badge.pending{background:#a16207;}\n"
        "table{width:100%;border-collapse:collapse;font-size:14px;"
        "margin:14px 0 6px;}\n"
        "td,th{border:1px solid #d4d4d8;padding:7px 10px;text-align:left;"
        "vertical-align:top;}\n"
        "th{width:190px;background:#f4f4f5;font-weight:600;}\n"
        ".hash{font-family:ui-monospace,Menlo,Consolas,monospace;"
        "font-size:12px;word-break:break-all;}\n"
        ".sigs{display:flex;gap:24px;margin-top:22px;}\n"
        ".sig{flex:1;border:1px solid #d4d4d8;padding:14px 16px;}\n"
        ".sig .lbl{font-size:11px;letter-spacing:.08em;text-transform:"
        "uppercase;color:#555;}\n"
        ".sig .nm{font-size:15px;font-weight:600;margin-top:6px;}\n"
        ".sig .rule{border-bottom:1px solid #111;height:44px;"
        "margin-top:10px;}\n"
        ".sig .meta{font-size:12px;color:#555;margin-top:6px;}\n"
        ".note{font-size:12px;color:#555;margin-top:18px;border-top:1px "
        "solid #d4d4d8;padding-top:10px;}\n"
        "@media print{body{padding:0;}.doc{max-width:none;}"
        ".sig{break-inside:avoid;}@page{size:A4;margin:16mm;}}\n"
        "</style></head><body><div class=\"doc\">\n");

    sb_append_cstr(sb, "<h1>CSV import receipt</h1>\n<div class=\"sub\">"
                       "Batch <span class=\"hash\">");
    sb_append_html_escaped(sb, b.id);
    sb_append_cstr(sb, "</span> &middot; immutable record of a "
                       "maker/checker stock import</div>\n");
    sb_appendf(sb, "<span class=\"badge %s\">%s</span>\n",
               b.status, b.status);

    sb_append_cstr(sb, "<table>\n<tr><th>File</th><td>");
    if (b.file_name[0]) sb_append_html_escaped(sb, b.file_name);
    else sb_append_cstr(sb, "(unnamed upload)");
    sb_append_cstr(sb, "</td></tr>\n<tr><th>Payload SHA-256</th>"
                       "<td class=\"hash\">");
    sb_append_html_escaped(sb, b.file_sha256);
    sb_appendf(sb, "</td></tr>\n<tr><th>Size</th><td>%lld bytes</td></tr>\n",
               b.file_bytes);
    sb_appendf(sb,
        "<tr><th>Rows</th><td>%lld total &middot; %lld clean &middot; "
        "%lld rejected</td></tr>\n",
        b.total_rows, b.clean_rows, b.reject_rows);
    if (!strcmp(b.status, "applied")) {
        sb_appendf(sb,
            "<tr><th>Outcome</th><td>Applied %lld row(s), %lld unchanged, "
            "%lld rejected.</td></tr>\n",
            b.applied_rows, b.unchanged_rows,
            b.reject_rows < 0 ? 0 : b.reject_rows);
    } else if (!strcmp(b.status, "rejected")) {
        sb_append_cstr(sb,
            "<tr><th>Outcome</th><td>Rejected - nothing was applied."
            "</td></tr>\n");
    } else {
        sb_append_cstr(sb,
            "<tr><th>Outcome</th><td>Pending - not yet checked."
            "</td></tr>\n");
    }
    sb_append_cstr(sb, "<tr><th>Staged by</th><td>");
    sb_append_html_escaped(sb, b.maker_name);
    sb_appendf(sb, " (%s) &middot; %s</td></tr>\n",
               b.maker_id, b.made_at);
    sb_append_cstr(sb, "<tr><th>Checked by</th><td>");
    if (b.checked_at[0]) {
        sb_append_html_escaped(sb, b.checker_name);
        sb_appendf(sb, " (%s) &middot; %s", b.checker_id, b.checked_at);
    } else {
        sb_append_cstr(sb, "awaiting signature");
    }
    sb_append_cstr(sb, "</td></tr>\n<tr><th>Receipt SHA-256</th>"
                       "<td class=\"hash\">");
    sb_append_html_escaped(sb, rhash);
    sb_append_cstr(sb, "</td></tr>\n</table>\n");

    sb_append_cstr(sb, "<div class=\"sigs\">\n<div class=\"sig\">"
                       "<div class=\"lbl\">Maker</div><div class=\"nm\">");
    sb_append_html_escaped(sb, b.maker_name);
    sb_append_cstr(sb, "</div><div class=\"rule\"></div>"
                       "<div class=\"meta\">");
    sb_append_html_escaped(sb, b.maker_id);
    sb_appendf(sb, " &middot; %s</div></div>\n", b.made_at);
    sb_append_cstr(sb, "<div class=\"sig\"><div class=\"lbl\">Checker</div>"
                       "<div class=\"nm\">");
    if (b.checked_at[0]) sb_append_html_escaped(sb, b.checker_name);
    else sb_append_cstr(sb, "awaiting signature");
    sb_append_cstr(sb, "</div><div class=\"rule\"></div>"
                       "<div class=\"meta\">");
    if (b.checked_at[0]) {
        sb_append_html_escaped(sb, b.checker_id);
        sb_appendf(sb, " &middot; %s", b.checked_at);
    }
    sb_append_cstr(sb, "</div></div>\n</div>\n");

    sb_append_cstr(sb,
        "<div class=\"note\">Generated from the immutable import_batches "
        "row: the payload SHA-256 proves the approved file is "
        "byte-identical to the uploaded one; the receipt SHA-256 covers "
        "batch id, payload hash, both parties and the timestamps. Print "
        "this page for the paper file (A4 print styles included).</div>\n"
        "</div></body></html>\n");

    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}

// GET /pos/stocks/provenance - the audit trail page: recent exports
// (append-only export_logs) and recent import batches with their
// maker -> checker chain. Linked from the stocks toolbar.
void serve_pos_stocks_provenance(Serve_Context *sc) {
    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Import / export audit", "/pos/stocks");

    sb_append_cstr(sb, "<h2 class=\"text-lg font-semibold mb-2\">"
                       "Exports (append-only)</h2>");

    static const char *const eq[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "SELECT e.at, e.kind, COALESCE(e.file_name,''), e.bytes, "
                   "COALESCE(e.row_count, -1), e.file_sha256, u.name "
            "FROM export_logs e JOIN users u ON u.id = e.user_id "
            "ORDER BY e.at DESC LIMIT 50;",
        [SQL_MYSQL] =
            "SELECT e.at, e.kind, COALESCE(e.file_name,''), e.bytes, "
                   "COALESCE(e.row_count, -1), e.file_sha256, u.name "
            "FROM export_logs e JOIN users u ON u.id = e.user_id "
            "ORDER BY e.at DESC LIMIT 50;",
        [SQL_POSTGRES] =
            "SELECT e.at, e.kind, COALESCE(e.file_name,''), e.bytes, "
                   "COALESCE(e.row_count, -1), e.file_sha256, u.name "
            "FROM export_logs e JOIN users u ON u.id = e.user_id "
            "ORDER BY e.at DESC LIMIT 50;",
    };
    sql_stmt st = {0};
    bool any = false;
    if (sql_prepare(db, eq[db->lang], &st)) {
        sb_append_cstr(sb,
            "<table class=\"mb-4 text-sm border cat:border-gray-300 "
            "\"><thead><tr>"
            "<th class=\"px-2 py-1 text-left\">When</th>"
            "<th class=\"px-2 py-1 text-left\">Kind</th>"
            "<th class=\"px-2 py-1 text-left\">File</th>"
            "<th class=\"px-2 py-1 text-left\">Rows</th>"
            "<th class=\"px-2 py-1 text-left\">Bytes</th>"
            "<th class=\"px-2 py-1 text-left\">SHA-256</th>"
            "<th class=\"px-2 py-1 text-left\">By</th>"
            "</tr></thead><tbody>");
        while (sql_step(&st) == SQL_ROW) {
            any = true;
            const char *v;
            char at[40] = {0}, kind[32] = {0}, fname[128] = {0};
            char sha[72] = {0}, who[128] = {0};
            snprintf(at, sizeof at, "%s",
                     (v = sql_col_text(&st, 0)) ? v : "");
            snprintf(kind, sizeof kind, "%s",
                     (v = sql_col_text(&st, 1)) ? v : "");
            snprintf(fname, sizeof fname, "%s",
                     (v = sql_col_text(&st, 2)) ? v : "");
            snprintf(sha, sizeof sha, "%s",
                     (v = sql_col_text(&st, 5)) ? v : "");
            snprintf(who, sizeof who, "%s",
                     (v = sql_col_text(&st, 6)) ? v : "");
            long long bytes = sql_col_int64(&st, 3);
            long long rows  = sql_col_int64(&st, 4);
            sb_append_cstr(sb, "<tr data-export-log>");
            sb_appendf(sb, "<td class=\"px-2 py-1\">%s</td>"
                           "<td class=\"px-2 py-1\">", at);
            sb_append_html_escaped(sb, kind);
            sb_append_cstr(sb, "</td><td class=\"px-2 py-1\">");
            sb_append_html_escaped(sb, fname);
            sb_appendf(sb, "</td><td class=\"px-2 py-1\">%lld</td>"
                           "<td class=\"px-2 py-1\">%lld</td>"
                           "<td class=\"px-2 py-1 font-mono\">%.16s&hellip;"
                           "</td><td class=\"px-2 py-1\">",
                       rows, bytes, sha);
            sb_append_html_escaped(sb, who);
            sb_append_cstr(sb, "</td></tr>");
        }
        sb_append_cstr(sb, "</tbody></table>");
    }
    sql_finalize(&st);
    if (!any)
        sb_append_cstr(sb,
            "<div class=\"mb-4 text-sm cat:text-gray-600\">No exports logged "
            "yet.</div>");

    sb_append_cstr(sb, "<h2 class=\"text-lg font-semibold mb-2\">"
                       "Import batches (maker &rarr; checker)</h2>");
    static const char *const bq[SQL_LANG_COUNT] = {
        [SQL_SQLITE] =
            "SELECT b.id, COALESCE(b.file_name,''), b.status, b.clean_rows, "
                   "b.reject_rows, u.name, COALESCE(c.name,''), b.made_at "
            "FROM import_batches b "
            "JOIN users u ON u.id = b.maker_id "
            "LEFT JOIN users c ON c.id = b.checker_id "
            "ORDER BY b.made_at DESC LIMIT 50;",
        [SQL_MYSQL] =
            "SELECT b.id, COALESCE(b.file_name,''), b.status, b.clean_rows, "
                   "b.reject_rows, u.name, COALESCE(c.name,''), b.made_at "
            "FROM import_batches b "
            "JOIN users u ON u.id = b.maker_id "
            "LEFT JOIN users c ON c.id = b.checker_id "
            "ORDER BY b.made_at DESC LIMIT 50;",
        [SQL_POSTGRES] =
            "SELECT b.id, COALESCE(b.file_name,''), b.status, b.clean_rows, "
                   "b.reject_rows, u.name, COALESCE(c.name,''), b.made_at "
            "FROM import_batches b "
            "JOIN users u ON u.id = b.maker_id "
            "LEFT JOIN users c ON c.id = b.checker_id "
            "ORDER BY b.made_at DESC LIMIT 50;",
    };
    any = false;
    if (sql_prepare(db, bq[db->lang], &st)) {
        sb_append_cstr(sb,
            "<table class=\"mb-4 text-sm border cat:border-gray-300 "
            "\"><thead><tr>"
            "<th class=\"px-2 py-1 text-left\">Staged</th>"
            "<th class=\"px-2 py-1 text-left\">Batch</th>"
            "<th class=\"px-2 py-1 text-left\">File</th>"
            "<th class=\"px-2 py-1 text-left\">Status</th>"
            "<th class=\"px-2 py-1 text-left\">Clean / rejected</th>"
            "<th class=\"px-2 py-1 text-left\">Maker</th>"
            "<th class=\"px-2 py-1 text-left\">Checker</th>"
            "</tr></thead><tbody>");
        while (sql_step(&st) == SQL_ROW) {
            any = true;
            const char *v;
            char bid[40] = {0}, fname[128] = {0}, status[16] = {0};
            char maker[128] = {0}, checker[128] = {0}, at[40] = {0};
            snprintf(bid, sizeof bid, "%s",
                     (v = sql_col_text(&st, 0)) ? v : "");
            snprintf(fname, sizeof fname, "%s",
                     (v = sql_col_text(&st, 1)) ? v : "");
            snprintf(status, sizeof status, "%s",
                     (v = sql_col_text(&st, 2)) ? v : "");
            snprintf(maker, sizeof maker, "%s",
                     (v = sql_col_text(&st, 5)) ? v : "");
            snprintf(checker, sizeof checker, "%s",
                     (v = sql_col_text(&st, 6)) ? v : "");
            snprintf(at, sizeof at, "%s",
                     (v = sql_col_text(&st, 7)) ? v : "");
            long long clean = sql_col_int64(&st, 3);
            long long rej   = sql_col_int64(&st, 4);
            sb_append_cstr(sb, "<tr data-import-batch>");
            sb_appendf(sb, "<td class=\"px-2 py-1\">%s</td>"
                           "<td class=\"px-2 py-1 font-mono\">"
                           "<a href=\"/pos/stocks/import?batch=",
                       at);
            sb_append_html_escaped(sb, bid);
            sb_append_cstr(sb, "\" class=\"underline\">");
            sb_append_buf(sb, bid, 8);
            sb_append_cstr(sb, "&hellip;</a></td>"
                               "<td class=\"px-2 py-1\">");
            sb_append_html_escaped(sb, fname);
            sb_appendf(sb, "</td><td class=\"px-2 py-1\">%s</td>"
                           "<td class=\"px-2 py-1\">%lld / %lld</td>"
                           "<td class=\"px-2 py-1\">",
                       status, clean, rej);
            sb_append_html_escaped(sb, maker);
            sb_append_cstr(sb, "</td><td class=\"px-2 py-1\">");
            if (checker[0]) sb_append_html_escaped(sb, checker);
            else sb_append_cstr(sb, "&mdash;");
            sb_append_cstr(sb, "</td></tr>");
        }
        sb_append_cstr(sb, "</tbody></table>");
    }
    sql_finalize(&st);
    if (!any)
        sb_append_cstr(sb,
            "<div class=\"mb-4 text-sm cat:text-gray-600\">No import batches "
            "yet.</div>");

    sb_append_cstr(sb,
        "<a href=\"/pos/stocks\" class=\"underline text-sm\">"
        "Back to stocks</a>");
    render_page_footer(sb);
    db_close(db);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}
