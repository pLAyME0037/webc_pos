#ifndef CORE_REPORT_H_
#define CORE_REPORT_H_

#include "src/http/serve.h"

// How a result column is printed. TEXT is verbatim; NUM/MONEY are treated as
// numbers (right-aligned, thousands-grouped; MONEY keeps 2 decimals) and are
// summed into a totals row; DATE humanizes an ISO stamp ("05 Oct 2026, 11:56").
typedef enum {
    REPORT_COL_TEXT,
    REPORT_COL_NUM,
    REPORT_COL_MONEY,
    REPORT_COL_DATE,
} Report_Col_Type;

// One result column: the label AND how it prints, grouped in a single entry
// so a report declares both in one array (this used to be two parallel
// arrays, headers[] + col_types[], which could drift apart). The label is
// the Khmer fallback; at render time it pairs with the derived tr() key
// report.<id>.col.<i> (i = position in this array).
typedef struct {
    const char     *label;
    Report_Col_Type type;
} Report_Column;

// Render elements of a document, individually suppressible per report via
// Report_Def.elements (0 = everything renders, the default). Splitting the
// document into named elements lets one report swap a single piece -- e.g.
// drop the letterhead for an internal listing -- without forking the build.
typedef enum {
    REPORT_EL_LETTERHEAD = 1u << 0, // Cambodian letterhead block (page 1)
    REPORT_EL_TITLE      = 1u << 1, // centered report title
    REPORT_EL_TABLE      = 1u << 2, // data table + totals row
    REPORT_EL_CHROME     = 1u << 3, // running imprint header/footer
} Report_Element;

// One entry of a report's period selector (wiki/finance.md 4.4/4.1):
// `value` is what the link puts in ?period=, `column` is the whitelisted
// view column it substitutes for {bucket}, `label` is the UI text. Only
// these values ever reach the SQL text - a query value outside the list
// is refused (400), never interpolated.
typedef struct {
    const char *value;   // ?period=day
    const char *column;  // {bucket} -> tx_day
    const char *label;   // "Day"
} Report_Bucket;

// One downloadable report: SQL runs verbatim (sqlite canonical -- the
// MVP queries are ANSI or view-backed), `headers` labels the result
// columns in Khmer (extra result columns fall back to index labels).
typedef struct {
    const char        *id;           // url segment: sales_summary -> /reports/sales_summary.pdf
    const char        *khmer_title;
    const char        *sql;
    const Report_Column *columns;    // label + print type, per result column
    size_t             column_count; // extra result columns fall back to TEXT

    // Period selector (NULL/0 = none): the report's SQL carries {bucket}.
    const Report_Bucket *buckets;
    size_t               bucket_count;

    // Per-report render elements; 0 = render every element (see
    // Report_Element). One report can suppress/swap a single piece --
    // e.g. drop the letterhead for an internal listing.
    unsigned elements;

    // Optional chrome overrides. Every field NULL means "shared default"
    // (the REPORT_HEADER_*/REPORT_FOOTER_* block in report.c, applied by
    // report_chrome()), so registry entries only state a real override.
    // The chrome prints on EVERY page via an ODF page-style header/footer
    // (injected into the FODT at convert time) and as the web sheet
    // header/footer (Stage C). The HEADER is the 3-column imprint (left
    // address / center label / right date+row count); a NULL `rheader`
    // keeps the dynamic generation timestamp+count cell. The FOOTER is a
    // 3-column table too; `rfooter` is injected as ODF MARKUP
    // (not escaped text) because it embeds the live PAGE_CURR/PAGE_LAST fields.
    // (The Kingdom/logo/memo letterhead is separate BODY content on page 1.)
    const char        *lheader;
    const char        *mheader;
    const char        *rheader;
    const char        *lfooter;
    const char        *mfooter;
    const char        *rfooter;
} Report_Def;

extern const Report_Def report_registry[];
extern const size_t     report_registry_count;

const Report_Def *report_find(const char *id);

// Stage 4/5 (wiki/finance.md 4.4): report parameters. A report whose SQL
// carries {from}/{to_excl} tokens is "dated" (report_has_range) and takes
// ?from=&to= -- inclusive YYYY-MM-DD; {to_excl} expands to the day AFTER
// `to`, so a DATETIME column (created_at) and a DATE column both bound with
// the same clause. A report with `buckets` takes ?period=<value>, matched
// against the whitelist and substituted for {bucket}. Malformed, unknown or
// inverted values are refused (false -> the handler answers 400). With no
// params the range defaults to the first of the current month .. today and
// the bucket to buckets[0], so a download is always bounded and grouped.
typedef struct {
    char                 from[11], to[11], to_excl[11];
    const Report_Bucket *bucket; // NULL when the report has no selector
} Report_Params;

bool report_has_range(const Report_Def *rep);
bool report_params(String_View query, const Report_Def *rep,
                   Report_Params *out);

// Build the print source: UTF-8 HTML with @page A4 + Khmer fonts. Emits the
// Cambodian letterhead (page 1) + report title, then the data table; the
// imprint header + footer (with live page numbers) are added to the page
// style during conversion. Writes the row count to `*n_rows_out` (the
// imprint header's right section shows it). `params` carries the range and
// bucket from report_params() (never NULL).
// Returns false on db failure or a range/token mismatch.
bool report_build_html(const Report_Def *rep, String_Builder *out,
                       size_t *n_rows_out, const Report_Params *params);

// Run LibreOffice headless on `html` (NUL-terminated), return malloc'd
// file bytes (`pdf` or `docx`) or NULL on any failure (timeout, crash,
// missing output -- logged; caller answers 502). Both formats route through
// FODT so the injected page-style header/footer + live page numbers survive;
// `rep`/`n_rows` supply the chrome text (`n_rows` = imprint row count). No
// server hang: the child is wrapped in `timeout`.
void *report_convert(const Report_Def *rep, size_t n_rows, const char *html,
                     const char *ext, size_t *out_len);

// HTTP handlers
void serve_reports_index(Serve_Context *sc);
void serve_report_download(Serve_Context *sc);

#endif // CORE_REPORT_H_
