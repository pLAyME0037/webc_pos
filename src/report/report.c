#define NOB_STRIP_PREFIX
#include "report.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "src/platform/platform.h"
#include <unistd.h>
#ifndef WEBC_WINDOWS
#  include <sys/wait.h>
#endif

#include "src/layout/footer.h"
#include "src/layout/header.h"
#include "src/db/db.h"
#include "src/helper/cells.h"
#include "src/http/utils.h"
#include "src/i18n/i18n.h"

static const Report_Column cols_sales_summary[] = {
    { "លេខបញ្ជាទិញ", REPORT_COL_TEXT },
    { "កាលបរិច្ឆេទ", REPORT_COL_DATE },
    { "សាខា",     REPORT_COL_TEXT },
    { "អតិថិជន",    REPORT_COL_TEXT },
    { "អ្នកលក់",     REPORT_COL_TEXT },
    { "តម្លៃសរុប",   REPORT_COL_MONEY },
    { "បានបង់",    REPORT_COL_MONEY },
    { "ដឹកជញ្ជូន",    REPORT_COL_TEXT },
};
static const Report_Column cols_daily_orders[] = {
    { "លេខបញ្ជាទិញ", REPORT_COL_TEXT },
    { "កាលបរិច្ឆេទ", REPORT_COL_DATE },
    { "តម្លៃសរុប", REPORT_COL_MONEY },
    { "ស្ថានភាព", REPORT_COL_TEXT },
};
static const Report_Column cols_low_stock[] = {
    { "ផលិតផល", REPORT_COL_TEXT },
    { "SKU", REPORT_COL_TEXT },
    { "ចំនួនសល់", REPORT_COL_NUM },
    { "កម្រិតអប្បបរមា", REPORT_COL_NUM },
    { "កម្រិតអតិបរមា", REPORT_COL_NUM },
};
static const Report_Column cols_product_ranking[] = {
    { "ផលិតផល", REPORT_COL_TEXT },
    { "ចំនួនលក់", REPORT_COL_NUM },
    { "ប្រាក់ចំណូល", REPORT_COL_MONEY },
};

static const Report_Column cols_trial_balance[] = {
    { "លេខគណនី", REPORT_COL_TEXT },
    { "ឈ្មោះគណនី", REPORT_COL_TEXT },
    { "ប្រភេទគណនី", REPORT_COL_TEXT },
    { "ទិសធម្មតា", REPORT_COL_TEXT },
    { "សរុបឥណទាន", REPORT_COL_MONEY },
    { "សរុបឥណពន្ធ", REPORT_COL_MONEY },
    { "តុល្យសេសសល់", REPORT_COL_MONEY },
};

static const Report_Column cols_income_statement[] = {
    { "រយៈពេល", REPORT_COL_TEXT },
    { "សាខា", REPORT_COL_TEXT },
    { "ប្រភេទគណនី", REPORT_COL_TEXT },
    { "លេខគណនី", REPORT_COL_TEXT },
    { "ឈ្មោះគណនី", REPORT_COL_TEXT },
    { "ចំនួនទឹកប្រាក់", REPORT_COL_MONEY },
};

static const Report_Column cols_balance_sheet[] = {
    { "ប្រភេទគណនី", REPORT_COL_TEXT },
    { "លេខគណនី", REPORT_COL_TEXT },
    { "ឈ្មោះគណនី", REPORT_COL_TEXT },
    { "ចំនួនទឹកប្រាក់", REPORT_COL_MONEY },
};

static const Report_Column cols_ar_aging[] = {
    { "លេខវិក្កយបត្រ", REPORT_COL_TEXT },
    { "អតិថិជន", REPORT_COL_TEXT },
    { "កាលបរិច្ឆេទដល់", REPORT_COL_DATE },
    { "ឥណទាននៅសល់", REPORT_COL_MONEY },
    { "ថ្ងៃហួសកាល", REPORT_COL_NUM },
    { "ក្រុមអាយុកាល", REPORT_COL_TEXT },
};

static const Report_Column cols_ap_aging[] = {
    { "លេខវិក្កយបត្រ", REPORT_COL_TEXT },
    { "អ្នកផ្គត់ផ្គង់", REPORT_COL_TEXT },
    { "កាលបរិច្ឆេទដល់", REPORT_COL_DATE },
    { "បំណុលនៅសល់", REPORT_COL_MONEY },
    { "ថ្ងៃហួសកាល", REPORT_COL_NUM },
    { "ក្រុមអាយុកាល", REPORT_COL_TEXT },
};

static const Report_Column cols_budget_vs_actual[] = {
    { "រយៈពេល", REPORT_COL_TEXT },
    { "មូលដ្ឋានចំណាយ", REPORT_COL_TEXT },
    { "ឈ្មោះមូលដ្ឋានចំណាយ", REPORT_COL_TEXT },
    { "លេខគណនី", REPORT_COL_TEXT },
    { "ឈ្មោះគណនី", REPORT_COL_TEXT },
    { "ថវិកា", REPORT_COL_MONEY },
    { "ពិតប្រាកដ", REPORT_COL_MONEY },
    { "នៅសល់", REPORT_COL_MONEY },
};

static const Report_Column cols_payroll_run[] = {
    { "លេខការងារ", REPORT_COL_TEXT },
    { "រយៈពេល", REPORT_COL_TEXT },
    { "លេខបុគ្គលិក", REPORT_COL_TEXT },
    { "ឈ្មោះ", REPORT_COL_TEXT },
    { "ប្រាក់ខែគោល", REPORT_COL_MONEY },
    { "ប្រាក់ខែសរុប", REPORT_COL_MONEY },
    { "ពន្ធលើប្រាក់ខែ", REPORT_COL_MONEY },
    { "NSSF បុគ្គលិក", REPORT_COL_MONEY },
    { "ប្រាក់ខែទទួលបាន", REPORT_COL_MONEY },
    { "ចំណាយសរុបរបស់ក្រុមហ៊ុន", REPORT_COL_MONEY },
    { "ស្ថានភាព", REPORT_COL_TEXT },
};

static const Report_Column cols_stock_flow[] = {
    { "រយៈពេល", REPORT_COL_TEXT },
    { "ទិញចូល", REPORT_COL_MONEY },
    { "ថ្លៃដើមលក់", REPORT_COL_MONEY },
    { "ខូចខាត", REPORT_COL_MONEY },
};

static const Report_Column cols_stock_value[] = {
    { "SKU", REPORT_COL_TEXT },
    { "ផលិតផល", REPORT_COL_TEXT },
    { "សាខា", REPORT_COL_TEXT },
    { "ម៉ូដ", REPORT_COL_TEXT },
    { "ចំនួនសល់", REPORT_COL_NUM },
    { "តម្លៃ FIFO", REPORT_COL_MONEY },
};

static const Report_Column cols_stock_reconciliation[] = {
    { "សាខា", REPORT_COL_TEXT },
    { "SKU", REPORT_COL_TEXT },
    { "ម៉ូដ", REPORT_COL_TEXT },
    { "ស្តុកតាមបញ្ជី", REPORT_COL_NUM },
    { "ស្តុកតាមកាតាឡុក", REPORT_COL_NUM },
    { "ផលខុស", REPORT_COL_NUM },
};


// Period selector for stock_flow: the query value, the whitelisted
// v_finance_stock_flow_daily column it substitutes for {bucket}, and the
// label. Day/week/month/year are the buckets wiki/finance.md 4.1 pins.
static const Report_Bucket b_stock_flow[] = {
    { "day",   "tx_day",   "ថ្ងៃ" },
    { "week",  "tx_week",  "សប្តាហ៍" },
    { "month", "tx_month", "ខែ" },
    { "year",  "tx_year",  "ឆ្នាំ" },
};

// Live ODF page fields -- LibreOffice fills these at layout time (current
// page / total pages), which is the only way to get real pagination: the C
// code emits one blob and never knows how it will paginate. `rfooter` embeds
// them, so it is injected as ODF markup rather than escaped text.
#define PAGE_CURR \
    "<text:page-number text:select-page=\"current\">1</text:page-number>"
#define PAGE_LAST "<text:page-count>1</text:page-count>"
#define REPORT_HEADER_LEFT \
    "Delina Cafe សាខាក្រុងតាខ្មៅ ខេត្តកណ្តាល\n" \
    "សាខាក្រុងតាខ្មៅ ខេត្តកណ្តាល ទូរស័ព្ទលេខ ០១២ ៩៩៨ ៦៦៦\n"  // two row header on the left
#define REPORT_HEADER_MID "របាយការណ៏ផ្ទៃក្នុង"

#define REPORT_FOOTER_LEFT \
    "ប្រព័ន្ធគ្រប់គ្រងហាង · ឯកសារសម្រាប់ប្រើប្រាស់ខាងក្នុងប៉ុណ្ណោះ"
#define REPORT_FOOTER_MID "រៀបចំដោយក្រុមបច្ចេកទេស"
#define REPORT_FOOTER_RIGHT "PAGE "PAGE_CURR"-"PAGE_LAST

const Report_Def report_registry[] = {
    {
        .id = "sales_summary",
        .khmer_title = "របាយការណ៍លក់និងដឹកជញ្ជូន",
        .sql =
            "SELECT order_number, order_date, branch_name, customer_name, "
            "cashier_name, "
            "CASE WHEN currency_code = 'USD' "
            "THEN total_amount_minor / 100.0 "
            "ELSE total_amount_minor END AS total_amount, "
            "total_paid_khr AS total_paid, delivery_status "
            "FROM v_pos_sales_delivery_report "
            "WHERE order_date >= {from} AND order_date < {to_excl} "
            "ORDER BY order_date;",
        .columns = cols_sales_summary,
        .column_count = ARRAY_LEN(cols_sales_summary),    },
    {
        .id = "daily_orders",
        .khmer_title = "របាយការណ៍បញ្ជាទិញប្រចាំថ្ងៃ",
        .sql =
            "SELECT o.order_number, o.created_at, "
            "CASE WHEN o.currency_code = 'USD' "
            "THEN o.total_amount_minor / 100.0 "
            "ELSE o.total_amount_minor END AS total_amount, "
            "COALESCE(d.label, '') "
            "FROM orders o LEFT JOIN dictionaries d "
            "ON o.order_status_dict_id = d.id "
            "WHERE o.deleted_at IS NULL "
            "AND o.created_at >= {from} AND o.created_at < {to_excl} "
            "ORDER BY o.created_at DESC;",
        .columns = cols_daily_orders,
        .column_count = ARRAY_LEN(cols_daily_orders),    },
    {
        .id = "low_stock",
        .khmer_title = "របាយការណ៍ស្តុកទាប",
        .sql =
            "SELECT p.name, v.sku, s.quantity_milli / 1000.0, "
            "s.min_threshold_milli / 1000.0, s.max_threshold_milli / 1000.0 "
            "FROM inventory_stocks s "
            "JOIN products p ON s.product_id = p.id "
            "LEFT JOIN product_variants v ON s.variant_id = v.id "
            "WHERE s.deleted_at IS NULL AND p.deleted_at IS NULL "
            "AND s.quantity_milli <= s.min_threshold_milli "
            "ORDER BY s.quantity_milli;",
        .columns = cols_low_stock,
        .column_count = ARRAY_LEN(cols_low_stock),    },
    {
        .id = "product_ranking",
        .khmer_title = "ចំណាត់ថ្នាក់កំពូលផលិតផល",
        .sql =
            "SELECT p.name, SUM(oi.qty_milli) / 1000.0, "
            "SUM(oi.total_line_minor) "
            "FROM order_items oi JOIN products p ON oi.product_id = p.id "
            "JOIN orders o ON oi.order_id = o.id "
            "AND o.deleted_at IS NULL "
            "AND o.created_at >= {from} AND o.created_at < {to_excl} "
            "WHERE oi.deleted_at IS NULL AND p.deleted_at IS NULL "
            "GROUP BY p.id, p.name ORDER BY 2 DESC;",
        .columns = cols_product_ranking,
        .column_count = ARRAY_LEN(cols_product_ranking),    },
    {
        .id = "trial_balance",
        .khmer_title = "តារាងតុល្យបញ្ជី",
        .sql =
            "SELECT coa.account_code, coa.account_name, coa.account_type, "
            "coa.normal_balance, "
            "COALESCE(SUM(CASE WHEN jl.entry_type = 'DEBIT' "
            "THEN jl.base_amount_khr ELSE 0 END), 0), "
            "COALESCE(SUM(CASE WHEN jl.entry_type = 'CREDIT' "
            "THEN jl.base_amount_khr ELSE 0 END), 0), "
            "COALESCE(SUM(CASE "
            "WHEN coa.normal_balance = 'DEBIT' AND jl.entry_type = 'DEBIT' "
            "THEN jl.base_amount_khr "
            "WHEN coa.normal_balance = 'DEBIT' AND jl.entry_type = 'CREDIT' "
            "THEN -jl.base_amount_khr "
            "WHEN coa.normal_balance = 'CREDIT' AND jl.entry_type = 'CREDIT' "
            "THEN jl.base_amount_khr "
            "ELSE -jl.base_amount_khr END), 0) "
            "FROM chart_of_accounts coa "
            "LEFT JOIN journal_lines jl ON jl.account_id = coa.id "
            "AND jl.journal_entry_id IN "
            "(SELECT id FROM journal_entries WHERE status = 'POSTED' "
            "AND posted_at >= {from} AND posted_at < {to_excl}) "
            "WHERE coa.is_postable = 1 "
            "GROUP BY coa.id, coa.account_code, coa.account_name, "
            "coa.account_type, coa.normal_balance "
            "ORDER BY coa.account_code;",
        .columns = cols_trial_balance,
        .column_count = ARRAY_LEN(cols_trial_balance),    },
    {
        .id = "income_statement",
        .khmer_title = "របាយការណ៍ចំណូលចំណាយ",
        .sql =
            "SELECT e.period_id, o.ou_code, a.account_type, a.account_code, "
            "a.account_name, SUM(CASE "
            "WHEN a.account_type = 'REVENUE' AND l.entry_type = 'CREDIT' THEN l.base_amount_khr "
            "WHEN a.account_type = 'REVENUE' AND l.entry_type = 'DEBIT' THEN -l.base_amount_khr "
            "WHEN a.account_type IN ('COGS', 'EXPENSE') AND l.entry_type = 'DEBIT' "
            "THEN l.base_amount_khr "
            "ELSE -l.base_amount_khr END) AS amount_khr "
            "FROM journal_entries e JOIN journal_lines l "
            "ON l.journal_entry_id = e.id "
            "JOIN chart_of_accounts a ON l.account_id = a.id "
            "LEFT JOIN org_units o ON e.org_unit_id = o.id "
            "WHERE e.status = 'POSTED' AND a.account_type IN "
            "('REVENUE', 'EXPENSE') "
             "AND e.posted_at >= {from} AND e.posted_at < {to_excl} "
            "GROUP BY e.period_id, o.ou_code, a.account_type, a.account_code, "
            "a.account_name ORDER BY e.period_id, a.account_code;",
        .columns = cols_income_statement,
        .column_count = ARRAY_LEN(cols_income_statement),    },
    {
        .id = "balance_sheet",
        .khmer_title = "តារាងស្ថានភាពហិរញ្ញវត្ថុ",
        .sql =
            "SELECT a.account_type, a.account_code, a.account_name, "
            "SUM(CASE WHEN a.normal_balance = 'DEBIT' "
            "THEN CASE WHEN l.entry_type = 'DEBIT' THEN l.base_amount_khr "
            "ELSE -l.base_amount_khr END "
            "ELSE CASE WHEN l.entry_type = 'CREDIT' THEN l.base_amount_khr "
            "ELSE -l.base_amount_khr END END) AS balance_khr "
            "FROM journal_entries e JOIN journal_lines l "
            "ON l.journal_entry_id = e.id "
            "JOIN chart_of_accounts a ON l.account_id = a.id "
            "WHERE e.status = 'POSTED' AND a.account_type IN "
            "('ASSET', 'LIABILITY', 'EQUITY') "
            "AND e.posted_at >= {from} AND e.posted_at < {to_excl} "
            "GROUP BY a.account_type, a.account_code, a.account_name "
            "ORDER BY a.account_type, a.account_code;",
        .columns = cols_balance_sheet,
        .column_count = ARRAY_LEN(cols_balance_sheet),    },
    {
        .id = "ar_aging",
        .khmer_title = "អាយុកាលបំណុលអតិថិជន",
        .sql =
            "SELECT v.invoice_no, "
            "COALESCE((SELECT u.name FROM users u "
            "WHERE u.customer_id = v.customer_id "
            "AND u.deleted_at IS NULL LIMIT 1), v.customer_id), "
            "v.due_date, v.balance_due_khr, v.days_overdue, "
            "v.aging_bucket "
            "FROM v_ar_aging v "
            "WHERE v.due_date >= {from} AND v.due_date < {to_excl} "
            "ORDER BY v.due_date;",
        .columns = cols_ar_aging,
        .column_count = ARRAY_LEN(cols_ar_aging),    },
    {
        .id = "ap_aging",
        .khmer_title = "អាយុកាលបំណុលអ្នកផ្គត់ផ្គង់",
        .sql =
            "SELECT v.bill_number, COALESCE(vd.vendor_name, v.vendor_id), "
            "v.due_date, v.balance_due_khr, v.days_overdue, "
            "v.aging_bucket "
            "FROM v_ap_aging v "
            "LEFT JOIN vendors vd ON vd.id = v.vendor_id "
            "WHERE v.due_date >= {from} AND v.due_date < {to_excl} "
            "ORDER BY v.due_date;",
        .columns = cols_ap_aging,
        .column_count = ARRAY_LEN(cols_ap_aging),    },
    {
        .id = "budget_vs_actual",
        .khmer_title = "ថវិកាធៀបនឹងចំនួនជាក់ស្តែង",
        .sql =
            "SELECT v.period_code, v.cc_code, v.cc_name, "
            "v.account_code, v.account_name, v.budget_cap_khr, "
            "v.actual_khr, v.remaining_khr "
            "FROM v_budget_vs_actual v "
            "WHERE v.period_code >= substr({from}, 1, 7) "
            "AND v.period_code <= substr({to}, 1, 7) "
            "ORDER BY v.period_code, v.account_code;",
        .columns = cols_budget_vs_actual,
        .column_count = ARRAY_LEN(cols_budget_vs_actual),    },
    {
        .id = "payroll_run",
        .khmer_title = "ការដំណើរការបើកប្រាក់បៀវត្សរ៍",
        .sql =
            "SELECT v.run_code, v.period_code, v.staff_code, "
            "v.employee_name, v.base_salary_khr, v.gross_pay_khr, "
            "v.tax_on_salary_khr, v.nssf_employee_khr, v.net_pay_khr, "
            "v.total_company_cost_khr, v.run_status "
            "FROM v_payroll_run_report v "
            "WHERE v.period_code >= substr({from}, 1, 7) "
            "AND v.period_code <= substr({to}, 1, 7) "
            "ORDER BY v.run_code;",
        .columns = cols_payroll_run,
        .column_count = ARRAY_LEN(cols_payroll_run),    },
    {
        .id = "stock_flow",
        .khmer_title = "សន្តិបាទចរន្តស្តុក",
        .sql =
            "SELECT {bucket}, COALESCE(SUM(buy_in_khr), 0), "
            "COALESCE(SUM(cogs_khr), 0), COALESCE(SUM(shrinkage_khr), 0) "
            "FROM v_finance_stock_flow_daily "
            "GROUP BY {bucket} ORDER BY {bucket};",
        .columns = cols_stock_flow,
        .column_count = ARRAY_LEN(cols_stock_flow),        .buckets = b_stock_flow,
        .bucket_count = ARRAY_LEN(b_stock_flow),
    },
    {
        .id = "stock_value",
        .khmer_title = "តម្លៃស្តុក FIFO",
        .sql =
            "SELECT COALESCE(v.sku, ''), p.name, o.ou_code, "
            "COALESCE(v.variant_name, ''), s.quantity_milli / 1000.0, "
            "COALESCE((SELECT SUM((l.qty_remaining_milli * l.unit_cost_khr + 500) @DIV 1000) "
            "FROM stock_cost_lots l "
            "WHERE l.org_unit_id = s.org_unit_id "
            "AND l.product_id = s.product_id "
            "AND (l.variant_id = s.variant_id "
             "OR (l.variant_id IS NULL AND s.variant_id IS NULL)) "
            "AND l.qty_remaining_milli > 0), 0) "
            "FROM inventory_stocks s "
            "JOIN products p ON s.product_id = p.id "
            "JOIN org_units o ON s.org_unit_id = o.id "
            "LEFT JOIN product_variants v ON s.variant_id = v.id "
            "WHERE s.deleted_at IS NULL AND p.deleted_at IS NULL "
            "ORDER BY o.ou_code, v.sku;",
        .columns = cols_stock_value,
        .column_count = ARRAY_LEN(cols_stock_value),    },
    {
        // Drift = stock_ledger book sum minus inventory_stocks on-hand.
        // (wiki/finance.md 4.1 says SUM(balance_after); that would
        // double-count every earlier row, so the ledger's signed
        // qty_change_milli sum is the correct book figure.)
        .id = "stock_reconciliation",
        .khmer_title = "ផ្ទៀងផ្ទាត់ស្តុក",
        .sql =
            "SELECT o.ou_code, COALESCE(v.sku, ''), "
            "COALESCE(v.variant_name, ''), "
            "s.quantity_milli / 1000.0, "
            "COALESCE(l.ledger_qty, 0), "
            "COALESCE(l.ledger_qty, 0) - s.quantity_milli / 1000.0 "
            "FROM inventory_stocks s "
            "JOIN products p ON s.product_id = p.id "
            "JOIN org_units o ON s.org_unit_id = o.id "
            "LEFT JOIN product_variants v ON s.variant_id = v.id "
            "LEFT JOIN (SELECT stock_id, "
            "SUM(qty_change_milli) / 1000.0 AS ledger_qty "
            "FROM stock_ledger "
            "GROUP BY stock_id) l ON l.stock_id = s.id "
            "WHERE s.deleted_at IS NULL AND p.deleted_at IS NULL "
            "ORDER BY o.ou_code, v.sku;",
        .columns = cols_stock_reconciliation,
        .column_count = ARRAY_LEN(cols_stock_reconciliation),    },
};
const size_t report_registry_count = ARRAY_LEN(report_registry);

const Report_Def *report_find(const char *id) {
    for (size_t i = 0; i < report_registry_count; ++i) {
        if (strcmp(report_registry[i].id, id) == 0) return &report_registry[i];
    }
    return NULL;
}

// =========================================================================
// Source markup: UTF-8 HTML, @page A4 (spike winner over FODT -- A4
// honored by Writer/Web, NotoSansKhmer embedded, ~1 s, table fidelity ok)
// =========================================================================

// Print styling for the A4 table only. The Cambodian letterhead (Kingdom
// motto + logo + memo) + report title are BODY content starting the document
// on page 1 (see report_append_letterhead); the 3-column imprint header
// (shop / title / date+count) and the footer (live page numbers) repeat on
// every page via report_fodt_decorate. NOTE: LibreOffice's
// html->FODT import DROPS CSS backgrounds and cell borders (only paragraph
// properties survive), so the grid / dark header / zebra are emitted as
// presentational HTML attributes (border, cellpadding, bgcolor, <font color>)
// in report_build_html -- not as CSS. What remains here is @page geometry, the
// font stack, and the .num right-align (a paragraph property that does
// survive).
// Font stack: lead with a Latin face so digits, dates, order numbers and
// status words render with normal advances. Noto Sans Khmer is kept as a
// FALLBACK only -- putting it first made every Latin glyph take a wide
// Khmer advance, printing "2 9 2 4 0" instead of "29240". Latin faces have
// no Khmer glyphs, so Khmer text falls through to Noto Sans Khmer untouched.
#define REPORT_CSS                                                          \
    "@page { size: A4; margin: 1.6cm 1.4cm 1.5cm 1.4cm; }\n"                \
    "body { font-family: \"Noto Sans\", \"Liberation Sans\","               \
    " \"DejaVu Sans\", \"Noto Sans Khmer\", sans-serif;"                    \
    " font-size: 9.5pt; color: #1a1a1a; }\n"                                \
    ".num { text-align: right; font-variant-numeric: tabular-nums;"         \
    " white-space: nowrap; }\n"

static const char *report_shop_name(void) {
    const char *name = NULL;
    db_t *db = db_acquire(DB_PRIMARY);
    if (db) {
        sql_stmt stmt = {0};
        if (sql_prepare(db,
                "SELECT config_value FROM system_configs "
                "WHERE config_key = 'pos.shop_name' "
                "AND deleted_at IS NULL;", &stmt)) {
            if (sql_step(&stmt) == SQL_ROW) {
                const char *v = sql_col_text(&stmt, 0);
                if (v && v[0]) name = temp_strdup(v);
            }
            sql_finalize(&stmt);
        }
        db_release(db);
    }
    return name && name[0] ? name : tr("report.shop_default", "ហាង POS");
}

// Replace snprintf(..., tr("report.hdr.right_fmt", ...), ...) with token substitution.
static void report_format_right_hdr(char *out, size_t out_sz,
                                    const char *when, size_t n_rows) {
    if (!out || out_sz == 0) return;
    const char *fmt = tr("report.hdr.right_fmt",
                         "ថ្ងៃទាញយក: %s · ចំនួនស៊េរី: %zu");
    char count_buf[32];
    snprintf(count_buf, sizeof(count_buf), "%zu", n_rows);

    size_t pos = 0;
    for (const char *p = fmt; *p && pos + 1 < out_sz; ) {
        const char *rep = NULL;
        if (p[0] == '%' && p[1] == 's') {
            rep = when;
            p += 2;
        } else if (p[0] == '%' && p[1] == 'z' && p[2] == 'u') {
            rep = count_buf;
            p += 3;
        }
        if (rep) {
            while (*rep && pos + 1 < out_sz) {
                out[pos++] = *rep++;
            }
        } else {
            out[pos++] = *p++;
        }
    }
    out[pos] = '\0';
}
// Format a decimal string with thousands separators in the integer part and,
// for money, exactly two decimals. Non-numeric input (blank, a stray label)
// is emitted escaped so a mistyped column type never eats data. The fraction
// is preserved as-is for NUM (SUM can be fractional) but pinned to 2 for
// MONEY. Returns a temp-arena string that is safe to print unescaped.
static const char *report_format_number(const char *v, bool money) {
    if (!v || !v[0]) return money ? "0.00" : "0";
    const char *p = v;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    const char *dot = strchr(p, '.');
    size_t int_len = dot ? (size_t)(dot - p) : strlen(p);
    // Guard: anything that is not digits (or one dot) passes through escaped.
    bool plain = true;
    for (size_t i = 0; i < int_len; ++i) {
        if (p[i] < '0' || p[i] > '9') { plain = false; break; }
    }
    if (plain && dot) {
        for (const char *q = dot + 1; *q; ++q) {
            if (*q < '0' || *q > '9') { plain = false; break; }
        }
    }
    String_Builder sb = {0};
    if (!plain) {
        sb_append_html_escaped(&sb, v);
    } else {
        if (neg) sb_append_cstr(&sb, "-");
        for (size_t i = 0; i < int_len; ++i) {
            if (i > 0 && (int_len - i) % 3 == 0) sb_append_cstr(&sb, ",");
            sb_append_buf(&sb, p + i, 1);
        }
        if (money) {
            // Always two decimals: the DB stores "3990.0" (one digit) and
            // money must print 3,990.00 -- pad a short fraction with '0',
            // truncate a long one past the second digit.
            const char *f = dot ? dot + 1 : "";
            sb_appendf(&sb, ".%c%c", f[0] ? f[0] : '0', f[1] ? f[1] : '0');
        } else if (dot) {
            sb_append_cstr(&sb, ".");
            sb_append_cstr(&sb, dot + 1);
        }
    }
    sb_append_null(&sb);
    const char *r = temp_strdup(sb.items ? sb.items : "");
    sb_free(sb);
    return r;
}

// Column type for result column `ci`; extra columns beyond the declared list
// fall back to text.
static Report_Col_Type report_col_type(const Report_Def *rep, int ci) {
    if (!rep->columns || (size_t)ci >= rep->column_count)
        return REPORT_COL_TEXT;
    return rep->columns[ci].type;
}

// i18n wrappers for the registry strings (Stage 7). The registry itself is
// a static initializer and tr() reads the languages/translations tables, so
// the Khmer literals stay in the registry as fallbacks and every consumer
// pairs them with an ASCII key HERE, at render time. Keys are derived from
// the report id (+ column index / bucket value), so no parallel key array
// has to be kept in sync with the columns[].
static const char *report_title(const Report_Def *rep) {
    return tr(temp_sprintf("report.%s.title", rep->id), rep->khmer_title);
}

static const char *report_col_label(const Report_Def *rep, int ci) {
    if (!rep->columns || ci < 0 || (size_t)ci >= rep->column_count)
        return NULL;
    return tr(temp_sprintf("report.%s.col.%d", rep->id, ci),
              rep->columns[ci].label);
}

static const char *report_bucket_label(const Report_Def *rep, size_t bi) {
    if (!rep->buckets || bi >= rep->bucket_count) return "";
    const Report_Bucket *b = &rep->buckets[bi];
    return tr(temp_sprintf("report.%s.bucket.%s", rep->id, b->value),
              b->label);
}

// Does element `el` render for this report? A zero `elements` mask means
// "everything on" so untouched registry entries keep their old output.
static bool report_has_element(const Report_Def *rep, unsigned el) {
    return rep->elements == 0 || (rep->elements & el) != 0;
}

// Effective running chrome: a NULL field falls back to the shared default
// block (REPORT_HEADER_*/REPORT_FOOTER_*), so registry entries only carry
// a line when they genuinely override it. `rheader` keeps its NULL ->
// dynamic timestamp+row-count cell (that default is computed at the
// injection site, it is not a constant).
typedef struct {
    const char *lheader, *mheader, *rheader;
    const char *lfooter, *mfooter, *rfooter;
} Report_Chrome;

static Report_Chrome report_chrome(const Report_Def *rep) {
    Report_Chrome c = {
        .lheader = REPORT_HEADER_LEFT,
        .mheader = REPORT_HEADER_MID,
        .rheader = rep->rheader,
        .lfooter = REPORT_FOOTER_LEFT,
        .mfooter = REPORT_FOOTER_MID,
        .rfooter = REPORT_FOOTER_RIGHT,
    };
    if (rep->lheader) c.lheader = rep->lheader;
    if (rep->mheader) c.mheader = rep->mheader;
    if (rep->lfooter) c.lfooter = rep->lfooter;
    if (rep->mfooter) c.mfooter = rep->mfooter;
    if (rep->rfooter) c.rfooter = rep->rfooter;
    return c;
}

// Centered report title element (REPORT_EL_TITLE): split out of the
// letterhead template so a report can print one without the other.
static void report_render_title(String_Builder *out, const Report_Def *rep) {
    if (!report_has_element(rep, REPORT_EL_TITLE)) return;
    sb_append_cstr(out, "<p align=\"center\" style=\"margin:8px 0\"><b>");
    sb_append_html_escaped(out, report_title(rep));
    sb_append_cstr(out, "</b></p>\n");
}

// =========================================================================
// Cambodian official letterhead (body, page 1). The Kingdom motto is set
// centered in Khmer OS Muol (the formal Khmer face, installed system-wide);
// below it the shop logo + name sit left and the memo "from/to" right, in one
// borderless row; then the report title. This REPLACED the old page-style
// header -- the letterhead carries the identity now, so only the footer
// (live page numbers) repeats per page and nothing doubles up on page 1.
// =========================================================================

// The Cambodian letterhead strings (Kingdom motto, memo from/to, report
// titles) live in display/report/*.h.tt -- design rule: copy the user may
// change belongs to a template, not to C.
#define REPORT_LOGO_PATH "resource/image/user1.png"

// Append `n` bytes of `s` as base64. The logo is embedded as a data: URI so
// the html blob is self-contained -- the soffice child converts a copy in a
// temp dir, where a relative image path would not resolve.
static void sb_append_base64(String_Builder *sb, const unsigned char *s,
                             size_t n) {
    static const char tbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned)s[i] << 16;
        if (i + 1 < n) v |= (unsigned)s[i + 1] << 8;
        if (i + 2 < n) v |= (unsigned)s[i + 2];
        char c[4] = { tbl[(v >> 18) & 63], tbl[(v >> 12) & 63],
                      (i + 1 < n) ? tbl[(v >> 6) & 63] : '=',
                      (i + 2 < n) ? tbl[v & 63] : '=' };
        sb_append_buf(sb, c, 4);
    }
}

// Load the shop logo and sniff its MIME from magic bytes (user1.png is really
// a JPEG). Fills `b64` (raw base64) and `*mime`. Returns false if unreadable,
// in which case the letterhead template emits no <img> (the shop name still
// prints).
static bool report_logo_data(String_Builder *b64, const char **mime) {
    String_Builder img = {0};
    if (!read_entire_file(REPORT_LOGO_PATH, &img)) { sb_free(img); return false; }
    *mime = "image/png";
    if (img.count >= 2 && (unsigned char)img.items[0] == 0xFF
        && (unsigned char)img.items[1] == 0xD8)
        *mime = "image/jpeg";
    sb_append_base64(b64, (const unsigned char *)img.items, img.count);
    sb_free(img);
    return true;
}

// Emit the letterhead + report title at the top of the body (page 1). The
// markup and the Cambodian copy live in display/report/letterhead.h.tt
// (design rule: state-driven HTML belongs to a template); this host feeds it
// the logo bytes, the shop name and the report title. The centered title is
// a separate element (report_render_title) -- a report may print one
// without the other via its `elements` mask.
static void report_append_letterhead(String_Builder *out, const Report_Def *rep) {
    if (!report_has_element(rep, REPORT_EL_LETTERHEAD)) return;
    (void)rep; // the template no longer prints the title (own element now)
String_Builder *sb = out;
#include "build/h_to_html/report/letterhead.h"
}

// =========================================================================
// Stage 4: date/period range (wiki/finance.md 4.4)
// =========================================================================

static void sb_replace_str(String_Builder *out, const char *s,
                           const char *from, const char *to);

static int date_month_days(int y, int m) {
    static const int days[12] = {31, 28, 31, 30, 31, 30,
                                 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return days[m - 1];
}

// Fixed-width digit write: a plain snprintf("%04d-%02d-%02d") can claim
// truncation for an unbounded int, and the bound really is 11 bytes.
static void date_write(char out[11], int y, int m, int day) {
    if (y > 9999) { y = 9999; m = 12; day = 31; } // range ceiling
    out[0]  = (char)('0' + (y / 1000) % 10);
    out[1]  = (char)('0' + (y / 100) % 10);
    out[2]  = (char)('0' + (y / 10) % 10);
    out[3]  = (char)('0' + y % 10);
    out[4]  = '-';
    out[5]  = (char)('0' + m / 10);
    out[6]  = (char)('0' + m % 10);
    out[7]  = '-';
    out[8]  = (char)('0' + day / 10);
    out[9]  = (char)('0' + day % 10);
    out[10] = 0;
}

// YYYY-MM-DD + delta days -> out (11 bytes). Gregorian arithmetic; the
// shifts used here are bounded by the preset periods (<= ~1 year).
static void date_shift(const char *d, int delta, char out[11]) {
    int y = (d[0] - '0') * 1000 + (d[1] - '0') * 100 + (d[2] - '0') * 10
          + (d[3] - '0');
    int m = (d[5] - '0') * 10 + (d[6] - '0');
    int day = (d[8] - '0') * 10 + (d[9] - '0');
    day += delta;
    while (day > date_month_days(y, m)) {
        day -= date_month_days(y, m);
        if (++m > 12) { m = 1; ++y; }
    }
    while (day < 1) {
        if (--m < 1) { m = 12; --y; }
        day += date_month_days(y, m);
    }
    date_write(out, y, m, day);
}

// A bound is exactly YYYY-MM-DD and a real calendar date (2026-02-30 is a
// typo, not a leap-day range end).
static bool date_valid(const char *d) {
    if (strlen(d) != 10) return false;
    for (int i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) { if (d[i] != '-') return false; }
        else if (d[i] < '0' || d[i] > '9') return false;
    }
    int y = (d[0] - '0') * 1000 + (d[1] - '0') * 100 + (d[2] - '0') * 10
          + (d[3] - '0');
    int m = (d[5] - '0') * 10 + (d[6] - '0');
    int day = (d[8] - '0') * 10 + (d[9] - '0');
    if (y < 1900 || y > 9999 || m < 1 || m > 12) return false;
    return day >= 1 && day <= date_month_days(y, m);
}

bool report_has_range(const Report_Def *rep) {
    return strstr(rep->sql, "{from}") != NULL;
}

bool report_params(String_View query, const Report_Def *rep,
                   Report_Params *out) {
    String_View f = {0}, t = {0}, p = {0};
    form_find(query, "from", &f);
    form_find(query, "to", &t);
    form_find(query, "period", &p);

    char from_in[11] = {0}, to_in[11] = {0};
    if (f.count) {
        if (f.count != 10) return false;
        memcpy(from_in, f.data, 10);
        if (!date_valid(from_in)) return false;
    }
    if (t.count) {
        if (t.count != 10) return false;
        memcpy(to_in, t.data, 10);
        if (!date_valid(to_in)) return false;
    }
    // Defaults: today, and the first day of `to`'s month (current month
    // when `to` was not picked) -- a bounded "this month" out of the box.
    if (!to_in[0]) {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        strftime(to_in, sizeof to_in, "%Y-%m-%d", &tmv);
    }
    if (!from_in[0]) snprintf(from_in, sizeof from_in, "%.8s01", to_in);
    if (strcmp(from_in, to_in) > 0) return false; // inverted range
    memcpy(out->from, from_in, 11);
    memcpy(out->to, to_in, 11);
    date_shift(to_in, 1, out->to_excl); // exclusive upper bound

    // Period bucket: whitelist match only -- the chosen COLUMN NAME is what
    // reaches the SQL text, so an unknown ?period= is a 400, never a value.
    out->bucket = NULL;
    if (rep->bucket_count) {
        out->bucket = &rep->buckets[0];
        if (p.count) {
            const Report_Bucket *hit = NULL;
            for (size_t i = 0; i < rep->bucket_count; ++i) {
                const char *v = rep->buckets[i].value;
                if (strlen(v) == p.count && memcmp(v, p.data, p.count) == 0) {
                    hit = &rep->buckets[i];
                    break;
                }
            }
            if (!hit) return false;
            out->bucket = hit;
        }
    }
    return true;
}

// One textual pass over `src` into `dst`: every occurrence of toks[k] is
// written as vals[k], everything else is copied verbatim. Single pass, so
// no buffer ever reads the bytes it is appending (sb_replace_str(aliasing
// it would) and no intermediate builder needs a hand-planted NUL); `dst`
// is NUL-terminated because sql_prepare() reads it as a C string.
static void sb_replace_tokens(String_Builder *dst, const char *src,
                              const char *const *toks, const char *const *vals,
                              size_t n)
{
    const size_t slen = strlen(src);
    size_t i = 0, run = 0;
    while (i < slen) {
        size_t hit = n;
        for (size_t k = 0; k < n; ++k) {
            const size_t tl = strlen(toks[k]);
            if (tl && i + tl <= slen && memcmp(src + i, toks[k], tl) == 0) {
                hit = k;
                break;
            }
        }
        if (hit == n) { ++i; continue; }
        sb_append_buf(dst, src + run, i - run);
        sb_append_cstr(dst, vals[hit]);
        i += strlen(toks[hit]);
        run = i;
    }
    sb_append_buf(dst, src + run, slen - run);
    sb_append_buf(dst, "", 1); // NUL-terminate
}

bool report_build_html(const Report_Def *rep, String_Builder *out,
                       size_t *n_rows_out, const Report_Params *params) {
    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) return false;
    if (!params) return false;
    if (report_has_range(rep) && !params->from[0]) return false;
    if (strstr(rep->sql, "{bucket}") && !params->bucket) return false;

    size_t n_rows = 0;
    int ncols = 0;
    bool ok = true;
    bool has_num = false;
    // Markup-free result collection: one formatted value string per cell
    // (flat nrows*ncols), per-column numeric flags, and the bold footer
    // row's formatted totals. The document markup itself lives in
    // display/report/doc.h.tt (design rule: state-driven HTML belongs to a
    // template).
    struct { const char **items; size_t count, capacity; } cells = {0};
    bool *is_num = NULL;
    double *totals = NULL;
    const char **totals_str = NULL;

    sql_stmt stmt = {0};
    // Parameter binding: {from}/{to_excl} become quoted ISO string literals
    // (every dialect compares ISO stamps lexically) and {bucket} becomes a
    // whitelisted view column from report_params() -- validated values only,
    // never raw user input. Reports without a token keep their text.
    String_Builder sql = {0};
    {
        char from_q[16], to_q[16], to_incl_q[16];
        snprintf(from_q, sizeof(from_q), "'%s'", params->from);
        snprintf(to_q, sizeof(to_q), "'%s'", params->to_excl);
        snprintf(to_incl_q, sizeof(to_incl_q), "'%s'", params->to);
        const char *const toks[] = { "{from}", "{to_excl}", "{to}", "{bucket}" };
        const char *const vals[] = {
            from_q, to_q, to_incl_q,
            params->bucket ? params->bucket->column : "",
        };
        sb_replace_tokens(&sql, rep->sql, toks, vals, 4);
    }
    if (!sql_prepare(db, sql.items, &stmt)) {
        sb_free(sql);
        ok = false;
        goto done;
    }
    sb_free(sql);
    ncols = sql_col_count(&stmt);
    {
        // ncols is fixed once the statement is prepared; size the columns on
        // the stack-free heap so a wide result cannot overflow a VLA.
        is_num = calloc((size_t)ncols, sizeof *is_num);
        totals = calloc((size_t)ncols, sizeof *totals);
        totals_str = calloc((size_t)ncols, sizeof *totals_str);
        if (!is_num || !totals || !totals_str) { ok = false; goto done; }
        for (int ci = 0; ci < ncols; ++ci) {
            Report_Col_Type t = report_col_type(rep, ci);
            is_num[ci] = (t == REPORT_COL_NUM || t == REPORT_COL_MONEY);
            if (is_num[ci]) has_num = true;
        }

        Sql_Step rc;
        while ((rc = sql_step(&stmt)) == SQL_ROW) {
            for (int ci = 0; ci < ncols; ++ci) {
                const char *v = sql_col_text(&stmt, ci);
                Report_Col_Type t = report_col_type(rep, ci);
                if (t == REPORT_COL_DATE) {
                    // Human date ("05 Oct 2026, 11:56") whether the stamp is
                    // date-only or carries a time; left-aligned like prose.
                    da_append(&cells, temp_strdup(md_date_human(v ? v : "")));
                } else if (is_num[ci]) {
                    totals[ci] += v ? atof(v) : 0.0;
                    da_append(&cells,
                              report_format_number(v, t == REPORT_COL_MONEY));
                } else {
                    da_append(&cells, temp_strdup(v ? v : ""));
                }
            }
            ++n_rows;
        }
        sql_finalize(&stmt);
        if (rc != SQL_DONE) {
            ok = false;
            goto done;
        }

        // A bold totals row reads the sum of every numeric column (money to 2
        // decimals); text/date cells in that row stay empty (the template
        // places the "Total" label in the first non-numeric column).
        if (has_num && n_rows > 0) {
            for (int ci = 0; ci < ncols; ++ci) {
                if (!is_num[ci]) continue;
                char buf[64];
                bool money = (report_col_type(rep, ci) == REPORT_COL_MONEY);
                if (money)
                    snprintf(buf, sizeof buf, "%.2f", totals[ci]);
                else if (totals[ci] == (double)(long long)totals[ci])
                    snprintf(buf, sizeof buf, "%lld", (long long)totals[ci]);
                else
                    snprintf(buf, sizeof buf, "%.2f", totals[ci]);
                totals_str[ci] = report_format_number(buf, money);
            }
        }
    }

    // The whole document: head + A4/CSS, the Cambodian letterhead (page 1),
    // the table shell with its header row (in <tbody>, NOT <thead> -- so
    // LibreOffice prints it once instead of repeating it per page), the zebra
    // data rows and the bold totals row. Zebra/grid/dark-header are
    // presentational bgcolor attributes because CSS backgrounds + borders do
    // not survive the html->FODT import.
    String_Builder *sb = out;
#define CELL(ri, ci) (cells.items[(size_t)(ri) * (size_t)ncols + (size_t)(ci)])
#   include "build/h_to_html/report/doc.h"
#undef CELL
    // report_convert() runs strlen() on this buffer, and a String_Builder
    // is NOT NUL-terminated by default -- without this the read runs past
    // the allocation into whatever heap follows (it once dragged geo
    // migration SQL into the last page).
    sb_append_null(out);

    if (n_rows_out) *n_rows_out = n_rows;

done:
    free(cells.items);
    free(is_num);
    free(totals);
    free(totals_str);
    db_release(db);
    return ok;
}

// =========================================================================
// Converter: soffice --headless wrapped in `timeout` (no hang on a wedged
// LibreOffice). One shared UserInstallation profile dir keeps starts warm
// and avoids a per-request profile litter; the work dir is a fresh
// mkdtemp removed on both paths.
//
// One path for both formats (pdf and docx), because the repeating imprint
// header/footer + live page numbers only exist in a Writer document:
//   step 1 -- open the html as Writer (infilter), export flat ODT (fodt).
//   step 2 -- patch letter -> A4 (Writer's html import ignores @page size),
//             then inject the page-style header/footer (report_fodt_decorate).
//   step 3 -- export that flat ODT to pdf or docx.
// Writer/Web (the old direct html->pdf path) has no page-style headers/
// footers and no page-number fields, so it cannot repeat a footer or
// show "Page X of Y" -- hence the FODT detour for pdf too.
// =========================================================================

static bool soffice_run(const char *soffice, const char *profile_url,
                        const char *dir, const char *infilter, // nullable
                        const char *convert_to, const char *in_path,
                        char *log, size_t log_sz)
{
#ifdef WEBC_WINDOWS
    (void) soffice;
    (void) profile_url;
    (void) dir;
    (void) infilter;
    (void) convert_to;
    (void) in_path;
    if (log && log_sz > 0) log[0] = '\0';
    nob_log(NOB_ERROR, "report_convert: not implemented on Windows");
    return false;
#else
    if (log && log_sz > 0) log[0] = '\0';
    int pfd[2];
    if (pipe(pfd) != 0) {
        nob_log(NOB_ERROR, "report_convert: pipe failed: %s", strerror(errno));
        return false;
    }

    char user_install[512];
    snprintf(user_install, sizeof user_install,
             "-env:UserInstallation=%s", profile_url);
    char infilter_arg[128];
    if (infilter != NULL) {
        snprintf(infilter_arg, sizeof infilter_arg, "--infilter=%s", infilter);
    }

    pid_t pid = fork();
    if (pid < 0) {
        nob_log(NOB_ERROR, "report_convert: fork failed: %s", strerror(errno));
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);

        char *args[12];
        int argc = 0;
        args[argc++] = "timeout";
        args[argc++] = "25";
        args[argc++] = (char *) soffice;
        args[argc++] = "--headless";
        args[argc++] = user_install;
        if (infilter != NULL) {
            args[argc++] = infilter_arg;
        }
        args[argc++] = "--convert-to";
        args[argc++] = (char *) convert_to;
        args[argc++] = "--outdir";
        args[argc++] = (char *) dir;
        args[argc++] = (char *) in_path;
        args[argc++] = NULL;

        execvp("timeout", args);
        _exit(127);
    }

    close(pfd[1]);
    size_t got = 0;
    while (log && log_sz > 1 && got < log_sz - 1) {
        ssize_t n = read(pfd[0], log + got, log_sz - 1 - got);
        if (n > 0) {
            got += (size_t) n;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        break;
    }
    if (log && log_sz > 0) log[got] = '\0';
    close(pfd[0]);

    int status = 0;
    pid_t w;
    do {
        w = waitpid(pid, &status, 0);
    } while (w < 0 && errno == EINTR);
    if (w < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        nob_log(NOB_ERROR, "report_convert: status=%d: %s", status,
                log ? log : "");
        return false;
    }
    return true;
#endif
}

static void sb_replace_str(String_Builder *out, const char *s,
                           const char *from, const char *to)
{
    size_t fl = strlen(from);
    for (const char *p = s; *p;) {
        const char *hit = NULL;
        for (const char *q = p; *q; ++q) {
            if (strncmp(q, from, fl) == 0) { hit = q; break; }
        }
        if (!hit) { sb_append_cstr(out, p); break; }
        sb_append_buf(out, p, (size_t)(hit - p));
        sb_append_cstr(out, to);
        p = hit + fl;
    }
}

// Letter -> A4 in the plain-text ODT (whole attribute replaced, so body
// styles can't be touched by accident).
static bool report_patch_a4(const char *path) {
    String_Builder sb = {0};
    if (!read_entire_file(path, &sb)) return false;
    sb_append_buf(&sb, "", 1); // NUL-terminate for the scanners below
    String_Builder out = {0};
    const char *text = (const char *)sb.items;
    sb_replace_str(&out, text,
                   "fo:page-width=\"8.5in\"", "fo:page-width=\"21cm\"");
    sb_append_buf(&out, "", 1);
    String_Builder out2 = {0};
    sb_replace_str(&out2, (const char *)out.items,
                   "fo:page-height=\"11in\"", "fo:page-height=\"29.7cm\"");
    sb_append_buf(&out2, "", 1);
    bool ok = false;
    FILE *f = fopen(path, "wb");
    if (f && out2.count > 1
        && fwrite(out2.items, 1, out2.count - 1, f) == out2.count - 1) {
        ok = true;
    }
    if (f) fclose(f);
    sb_free(sb);
    sb_free(out);
    sb_free(out2);
    if (!ok) nob_log(NOB_ERROR, "report_convert: a4 patch failed on %s", path);
    return ok;
}

// =========================================================================
// Running page footer (ODF page-style footer).
//
// The Cambodian letterhead lives in the body on page 1; only the footer (live
// page numbers) must repeat on every page. A PAGE-STYLE footer only exists in
// Writer (Writer/Web has none) -- so both pdf and docx route through FODT and
// we inject it here as a 3-column borderless table (a table, not tab stops, so
// a multi-line cell lines up), with a divider rule over the footer cells.
// =========================================================================

// Escape `s` for an ODF text run, turning embedded newlines into
// <text:line-break/> so multi-line notes keep their lineation inside a cell.
static void sb_append_odf_text(String_Builder *sb, const char *s) {
    if (!s) return;
    for (const char *p = s; *p; ++p) {
        switch (*p) {
        case '&':  sb_append_cstr(sb, "&amp;");               break;
        case '<':  sb_append_cstr(sb, "&lt;");                break;
        case '>':  sb_append_cstr(sb, "&gt;");                break;
        case '"':  sb_append_cstr(sb, "&quot;");              break;
        case '\'': sb_append_cstr(sb, "&apos;");              break;
        case '\n': sb_append_cstr(sb, "<text:line-break/>"); break;
        default:   sb_append_buf(sb, p, 1);                   break;
        }
    }
}

// One 3-column header/footer table. `right_markup` is injected raw (it is the
// ODF page-number field, already markup); left/mid/right text is escaped.
static void sb_append_hf_table(String_Builder *sb, const char *cell_style,
                               const char *left, const char *mid,
                               const char *right, bool right_markup) {
    sb_append_cstr(sb,
        "<table:table table:name=\"HF\" table:style-name=\"RptHFT\">"
        "<table:table-column table:style-name=\"RptCol1\"/>"
        "<table:table-column table:style-name=\"RptCol2\"/>"
        "<table:table-column table:style-name=\"RptCol3\"/>"
        "<table:table-row>");
    sb_appendf(sb, "<table:table-cell table:style-name=\"%s\">"
                   "<text:p text:style-name=\"RptL\">", cell_style);
    sb_append_odf_text(sb, left);
    sb_append_cstr(sb, "</text:p></table:table-cell>");
    sb_appendf(sb, "<table:table-cell table:style-name=\"%s\">"
                   "<text:p text:style-name=\"RptC\">", cell_style);
    sb_append_odf_text(sb, mid);
    sb_append_cstr(sb, "</text:p></table:table-cell>");
    sb_appendf(sb, "<table:table-cell table:style-name=\"%s\">"
                   "<text:p text:style-name=\"RptR\">", cell_style);
    if (right_markup) sb_append_cstr(sb, right ? right : "");
    else sb_append_odf_text(sb, right);
    sb_append_cstr(sb, "</text:p></table:table-cell>");
    sb_append_cstr(sb, "</table:table-row></table:table>");
}

// ODF styles for the header/footer tables: fixed column widths, a divider
// rule (bottom border on header cells, top border on footer cells) and small
// grey text. Injected into <office:automatic-styles>.
#define REPORT_HF_STYLES                                                    \
    "<style:style style:name=\"RptHFT\" style:family=\"table\">"            \
    "<style:table-properties style:width=\"18.2cm\" table:align=\"left\"/>" \
    "</style:style>"                                                        \
    "<style:style style:name=\"RptCol1\" style:family=\"table-column\">"    \
    "<style:table-column-properties style:column-width=\"8.5cm\"/>"         \
    "</style:style>"                                                        \
    "<style:style style:name=\"RptCol2\" style:family=\"table-column\">"    \
    "<style:table-column-properties style:column-width=\"4.5cm\"/>"         \
    "</style:style>"                                                        \
    "<style:style style:name=\"RptCol3\" style:family=\"table-column\">"    \
    "<style:table-column-properties style:column-width=\"5.2cm\"/>"         \
    "</style:style>"                                                        \
    "<style:style style:name=\"RptCellHdr\" style:family=\"table-cell\">"   \
    "<style:table-cell-properties fo:border-bottom=\"0.75pt solid #334155\""\
    " fo:padding=\"0.01in 0.04in 0.05in 0.04in\"/></style:style>"           \
    "<style:style style:name=\"RptCellFtr\" style:family=\"table-cell\">"   \
    "<style:table-cell-properties fo:border-top=\"0.75pt solid #334155\""   \
    " fo:padding=\"0.05in 0.04in 0.01in 0.04in\"/></style:style>"           \
    "<style:style style:name=\"RptL\" style:family=\"paragraph\">"          \
    "<style:paragraph-properties fo:text-align=\"start\"/>"                 \
    "<style:text-properties fo:font-size=\"8pt\" fo:color=\"#475569\"/>"    \
    "</style:style>"                                                        \
    "<style:style style:name=\"RptC\" style:family=\"paragraph\">"          \
    "<style:paragraph-properties fo:text-align=\"center\"/>"                \
    "<style:text-properties fo:font-size=\"8pt\" fo:color=\"#475569\"/>"    \
    "</style:style>"                                                        \
    "<style:style style:name=\"RptR\" style:family=\"paragraph\">"          \
    "<style:paragraph-properties fo:text-align=\"end\"/>"                   \
    "<style:text-properties fo:font-size=\"8pt\" fo:color=\"#475569\"/>"    \
    "</style:style>"

// Inject the running header/footer into the generated FODT (already
// letter->A4 patched by report_patch_a4; page margins come from the @page
// rule in REPORT_CSS, which the html import honors). We add the header/footer
// styles to <office:automatic-styles> and expand the body's self-closing
// "HTML" master-page with a <style:header>/<style:footer> holding the
// 3-column tables -- LibreOffice repeats them on every printed page.
static bool report_fodt_decorate(const char *path, const Report_Def *rep,
                                 size_t n_rows) {
    String_Builder sb = {0};
    if (!read_entire_file(path, &sb)) return false;
    sb_append_buf(&sb, "", 1); // NUL-terminate for the scanners below

    // Imprint header: shared-default address block (left) / report title
    // label (mid) / generated date + row count (right), repeated on every
    // page; footer carries the live page numbers. Per-report overrides come
    // from report_chrome(); REPORT_EL_CHROME suppresses the chrome
    // entirely. The Kingdom/logo/memo letterhead is separate BODY content
    // starting the document on page 1 (report_append_letterhead).
    char right_hdr[120];
    {
        char when[32] = {0};
        time_t now = time(NULL);
        struct tm tm_buf;
        localtime_r(&now, &tm_buf);
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm_buf);
        report_format_right_hdr(right_hdr, sizeof(right_hdr), when, n_rows);
    }
    Report_Chrome ch = report_chrome(rep);
    bool chrome_on = report_has_element(rep, REPORT_EL_CHROME);

    String_Builder hdr = {0};
    sb_append_cstr(&hdr, "<style:header>");
    if (chrome_on) {
        sb_append_hf_table(&hdr, "RptCellHdr",
                           tr("report.hdr.left", ch.lheader),
                           tr("report.hdr.mid", ch.mheader),
                           ch.rheader ? ch.rheader : right_hdr, false);
    }
    sb_append_cstr(&hdr, "</style:header>");

    String_Builder ftr = {0};
    sb_append_cstr(&ftr, "<style:footer>");
    if (chrome_on) {
        sb_append_hf_table(&ftr, "RptCellFtr",
                           tr("report.hdr.foot_left", ch.lfooter),
                           tr("report.hdr.foot_mid", ch.mfooter),
                           ch.rfooter, true);
    }
    sb_append_cstr(&ftr, "</style:footer>");

    // Scan the FODT: inject the styles after <office:automatic-styles> and
    // expand the body's "HTML" master-page (the one the body uses) with the
    // chrome; other master-pages are copied through untouched.
    const char *text = (const char *)sb.items;
    String_Builder out = {0};
    const char *p = text;
    while (*p) {
        const char *a = strstr(p, "<office:automatic-styles>");
        const char *m = strstr(p, "<style:master-page");
        if (!a && !m) { sb_append_cstr(&out, p); break; }
        if (m && (!a || m < a)) {
            sb_append_buf(&out, p, (size_t)(m - p));
            const char *sc = strstr(m, "/>");
            if (!sc) { sb_append_cstr(&out, m); break; }
            bool is_html = false;
            for (const char *q = m; q < sc; ++q)
                if (strncmp(q, "style:name=\"HTML\"", 17) == 0) { is_html = true; break; }
            if (is_html) {
                sb_append_buf(&out, m, (size_t)(sc - m)); // "<style:master-page ... "
                sb_append_cstr(&out, ">");
                sb_append_sv(&out, sb_to_sv(hdr));
                sb_append_sv(&out, sb_to_sv(ftr));
                sb_append_cstr(&out, "</style:master-page>");
            } else {
                sb_append_buf(&out, m, (size_t)(sc - m) + 2); // keep "/>"
            }
            p = sc + 2;
        } else {
            sb_append_buf(&out, p, (size_t)(a - p));
            sb_append_cstr(&out, "<office:automatic-styles>");
            sb_append_cstr(&out, REPORT_HF_STYLES);
            p = a + strlen("<office:automatic-styles>");
        }
    }
    sb_append_buf(&out, "", 1);

    bool ok = false;
    FILE *f = fopen(path, "wb");
    if (f && out.count > 1
        && fwrite(out.items, 1, out.count - 1, f) == out.count - 1) ok = true;
    if (f) fclose(f);
    sb_free(sb); sb_free(hdr); sb_free(ftr); sb_free(out);
    if (!ok) nob_log(NOB_ERROR, "report_fodt_decorate: write failed on %s", path);
    return ok;
}

void *report_convert(const Report_Def *rep, size_t n_rows, const char *html,
                     const char *ext, size_t *out_len) {
    const char *tmp_root = getenv("TMPDIR");
    if (!tmp_root || !tmp_root[0]) tmp_root = "/tmp";
    const char *soffice = getenv("WEBC_SOFFICE");
    if (!soffice || !soffice[0]) soffice = "soffice";

    char dir[256];
    snprintf(dir, sizeof dir, "%s/webc_report_XXXXXX", tmp_root);
    if (!mkdtemp(dir)) {
        nob_log(NOB_ERROR, "report_convert: mkdtemp failed");
        return NULL;
    }
    char html_path[320];
    char out_path[336];
    snprintf(html_path, sizeof html_path, "%s/report.html", dir);
    snprintf(out_path, sizeof out_path, "%s/report.%s", dir, ext);

    FILE *f = fopen(html_path, "wb");
    if (!f || fwrite(html, 1, strlen(html), f) != strlen(html)) {
        if (f) fclose(f);
        nob_log(NOB_ERROR, "report_convert: cannot write %s", html_path);
        unlink(html_path);
        rmdir(dir);
        return NULL;
    }
    fclose(f);

    const char *profile_url = temp_sprintf("file://%s/webc_lo_profile",
                                           tmp_root);
    char soffice_log[4096];
    char fodt_path[336];
    snprintf(fodt_path, sizeof fodt_path, "%s/report.fodt", dir);
    // Both pdf and docx route through FODT: Writer/Web (the direct html->pdf
    // path) has no page-style headers/footers or page-number fields, so the
    // running chrome + "Page X of Y" only survive via a Writer (flat ODT)
    // document. Step 1 opens the html as Writer and exports flat ODT; step 2
    // patches letter->A4 and injects the header/footer; step 3 exports the
    // requested format.
    bool made = soffice_run(soffice, profile_url, dir, "HTML (StarWriter)",
                            "fodt", html_path, soffice_log,
                            sizeof soffice_log)
                && report_patch_a4(fodt_path)
                && report_fodt_decorate(fodt_path, rep, n_rows)
                && soffice_run(soffice, profile_url, dir, NULL, ext,
                               fodt_path, soffice_log, sizeof soffice_log);
    unlink(fodt_path);

    String_Builder file = {0};
    bool loaded = made && read_entire_file(out_path, &file);
    if (!loaded) {
        nob_log(NOB_ERROR, "report_convert: no output %s (%s)", out_path,
                soffice_log);
        sb_free(file);
    }
    unlink(html_path);
    unlink(out_path);
    rmdir(dir);
    if (!loaded) return NULL;

    *out_len = file.count;
    return file.items; // realloc'd buffer, caller frees
}

// =========================================================================
// Handlers
// =========================================================================

void serve_reports_index(Serve_Context *sc) {
    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Reports", "/reports");

    // The list markup lives in display/report/index.h.tt (design rule:
    // state-driven HTML belongs to a template); this host feeds it the
    // registry of reports.
#include "build/h_to_html/report/index.h"

    render_page_footer(sb);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}

// Web A4 sheet envelope for ?raw=1 (UI/UX drive). The preview iframe gets
// a JSON config (translated imprint chrome + row count) and the sheet
// paginator; js/ReportSheets.js splits the continuous document into
// discrete A4 sheets (1240x1754 = A4 @150dpi, the same ratio as the
// iframe frame) with the imprint header/footer repeated on every sheet.
// The PDF/DOCX path never sees either -- report_convert() runs on the
// plain document, so LibreOffice cannot choke on the script.
static void json_append_str(String_Builder *sb, const char *s) {
    sb_append_cstr(sb, "\"");
    for (const unsigned char *p = (const unsigned char *)(s ? s : "");
         *p; ++p) {
        switch (*p) {
        case '"':  sb_append_cstr(sb, "\\\""); break;
        case '\\': sb_append_cstr(sb, "\\\\"); break;
        case '\n': sb_append_cstr(sb, "\\n");  break;
        case '\r': sb_append_cstr(sb, "\\r");  break;
        case '\t': sb_append_cstr(sb, "\\t");  break;
        default:
            if (*p < 0x20) sb_appendf(sb, "\\u%04x", *p);
            else sb_append_buf(sb, (const char *)p, 1);
        }
    }
    sb_append_cstr(sb, "\"");
}

static void report_append_sheet_envelope(String_Builder *doc,
                                         const Report_Def *rep,
                                         size_t n_rows)
{
    // Imprint chrome: same shared defaults, translations and dynamic
    // right cell as the FODT path in report_fodt_decorate().
    Report_Chrome ch = report_chrome(rep);
    char right_hdr[120];
    {
        char when[32] = {0};
        time_t now = time(NULL);
        struct tm tm_buf;
        localtime_r(&now, &tm_buf);
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm_buf);
        report_format_right_hdr(right_hdr, sizeof right_hdr, when, n_rows);
    }
    const char *hdr_right = right_hdr;
    if (ch.rheader != NULL) {
        hdr_right = ch.rheader;
    }

    String_Builder cfg = {0};
    sb_append_cstr(&cfg,
        "<script type=\"application/json\" id=\"rpt-cfg\">{\"title\":");
    json_append_str(&cfg, report_title(rep));
    sb_appendf(&cfg, ",\"chrome\":%s",
               report_has_element(rep, REPORT_EL_CHROME) ? "true" : "false");
    sb_append_cstr(&cfg, ",\"hdr\":{\"left\":");
    json_append_str(&cfg, tr("report.hdr.left", ch.lheader));
    sb_append_cstr(&cfg, ",\"mid\":");
    json_append_str(&cfg, tr("report.hdr.mid", ch.mheader));
    sb_append_cstr(&cfg, ",\"right\":");
    json_append_str(&cfg, hdr_right);
    sb_append_cstr(&cfg, "},\"ftr\":{\"left\":");
    json_append_str(&cfg, tr("report.hdr.foot_left", ch.lfooter));
    sb_append_cstr(&cfg, ",\"mid\":");
    json_append_str(&cfg, tr("report.hdr.foot_mid", ch.mfooter));
    sb_append_cstr(&cfg, ",\"page\":");
    json_append_str(&cfg, tr("report.sheet.page", "ទំព័រ"));
    sb_append_cstr(&cfg, "}}</script>"
                         "<script src=\"/js/ReportSheets.js\"></script>");

    // Splice the envelope in before </body> (append at EOF if a future
    // template drops the tag). The trailing NUL from report_build_html is
    // excluded from the search and re-attached so the raw handler's
    // strip-one-byte rule still holds.
    String_View sv = sb_to_sv(*doc);
    size_t n = sv.count;
    bool nul = n > 0 && sv.data[n - 1] == 0;
    if (nul) --n;
    size_t off = n;
    for (size_t i = 0; i + 7 <= n; ++i) {
        if (memcmp(sv.data + i, "</body>", 7) == 0) { off = i; break; }
    }
    String_Builder out = {0};
    sb_append_buf(&out, sv.data, off);
    sb_append_buf(&out, cfg.items, cfg.count);
    sb_append_buf(&out, sv.data + off, n - off);
    if (nul) sb_append_null(&out);
    sb_free(cfg);
    sb_free(*doc);
    *doc = out;
}

// /reports/<id>.html -- the range picker sitting above the downloadable
// report (wiki/finance.md 4.4): period preset links, the two downloads
// carrying the picked range, the row count, and a live preview of the A4
// document. `?raw=1` serves that document bare (the preview iframe's src).
static void serve_report_html(Serve_Context *sc, const Report_Def *rep,
                              const Report_Params *params) {
    String_Builder doc = {0};
    size_t n_rows = 0;
    if (!report_build_html(rep, &doc, &n_rows, params)) {
        sb_free(doc);
        serve_error(sc, 500);
        return;
    }
    String_View raw = {0};
    form_find(sc->query_string, "raw", &raw);
    if (raw.count == 1 && raw.data[0] == '1') {
        // Web A4 sheets: hand the iframe the chrome config + paginator
        // (report_append_sheet_envelope above). The PDF/DOCX path below
        // never calls this -- it converts the plain document.
        report_append_sheet_envelope(&doc, rep, n_rows);
        // report_build_html() appends a NUL for report_convert()'s strlen;
        // that byte must not ride along in an HTTP body.
        String_View body = sb_to_sv(doc);
        if (body.count && body.data[body.count - 1] == 0) --body.count;
        http_render_response(sc, 200, "text/html", body);
        sb_free(doc);
        return;
    }
    sb_free(doc);

    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "Reports", "/reports");

    // Template variables: the picked range (view.h.tt's date inputs), and
    // whether this report offers a range picker, a period-bucket selector,
    // or neither (snapshot note).
    const char *from = params->from;
    const char *to = params->to;
    bool bucketed = rep->bucket_count > 0;

    // Preset periods as plain links (deep-linkable, no JS): today, this
    // month, last month, this year -- each an inclusive from/to pair. The
    // picked period bucket rides along so a bucketed report stays bucketed.
    char period_pre[32] = {0};
    if (params->bucket)
        snprintf(period_pre, sizeof period_pre, "period=%s&",
                 params->bucket->value);
    char today[11], first[11], y_start[11], lm_to[11], lm_from[11];
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    strftime(today, sizeof today, "%Y-%m-%d", &tmv);
    date_write(first, tmv.tm_year + 1900, tmv.tm_mon + 1, 1);
    date_write(y_start, tmv.tm_year + 1900, 1, 1);
    date_shift(first, -1, lm_to); // last day of the previous month
    snprintf(lm_from, sizeof lm_from, "%.8s01", lm_to);

    char q_today[96], q_month[96], q_lastm[96], q_year[96];
    snprintf(q_today, sizeof q_today, "%sfrom=%s&to=%s",
             period_pre, today, today);
    snprintf(q_month, sizeof q_month, "%sfrom=%s&to=%s",
             period_pre, first, today);
    snprintf(q_lastm, sizeof q_lastm, "%sfrom=%s&to=%s",
             period_pre, lm_from, lm_to);
    snprintf(q_year, sizeof q_year, "%sfrom=%s&to=%s",
             period_pre, y_start, today);

    char href_pdf[224], href_docx[224], href_raw[256];
    snprintf(href_pdf, sizeof href_pdf, "/reports/%s.pdf?%sfrom=%s&to=%s",
             rep->id, period_pre, params->from, params->to);
    snprintf(href_docx, sizeof href_docx,
             "/reports/%s.docx?%sfrom=%s&to=%s",
             rep->id, period_pre, params->from, params->to);
    snprintf(href_raw, sizeof href_raw,
             "/reports/%s.html?raw=1&%sfrom=%s&to=%s",
             rep->id, period_pre, params->from, params->to);

    bool dated = report_has_range(rep);

#include "build/h_to_html/report/view.h"

    render_page_footer(sb);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}

void serve_report_download(Serve_Context *sc) {
    static const char prefix[] = "/reports/";
    const size_t prefix_len = sizeof(prefix) - 1;
    if (sc->uri.count <= prefix_len + 3
        || memcmp(sc->uri.data, prefix, prefix_len) != 0) {
        serve_error(sc, 404);
        return;
    }
    // /reports/<id>.<ext>; id charset-guarded below (no traversal, and a
    // clean filename for Content-Disposition).
    char id_ext[128];
    size_t n = sc->uri.count - prefix_len;
    if (n >= sizeof id_ext) { serve_error(sc, 404); return; }
    memcpy(id_ext, sc->uri.data + prefix_len, n);
    id_ext[n] = 0;

    char *dot = strrchr(id_ext, '.');
    if (!dot || dot == id_ext) { serve_error(sc, 404); return; }
    const char *ext = dot + 1;
    bool is_pdf = strcmp(ext, "pdf") == 0;
    bool is_docx = strcmp(ext, "docx") == 0;
    bool is_html = strcmp(ext, "html") == 0; // picker page (Stage 4)
    if (!is_pdf && !is_docx && !is_html) { serve_error(sc, 404); return; }
    *dot = 0;
    for (char *q = id_ext; *q; ++q) {
        char ch = *q;
        bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                  || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (!ok) { serve_error(sc, 404); return; }
    }
    const Report_Def *rep = report_find(id_ext);
    if (!rep) { serve_error(sc, 404); return; }

    // Stage 4/5 (wiki/finance.md 4.4): ?from=&to= bound every dated report
    // and ?period= picks its bucket; a malformed or unknown value is a typo
    // (400), not a silent ignore.
    Report_Params params;
    if (!report_params(sc->query_string, rep, &params)) {
        serve_error(sc, 400);
        return;
    }
    if (is_html) { serve_report_html(sc, rep, &params); return; }

    String_Builder html = {0};
    size_t n_rows = 0;
    if (!report_build_html(rep, &html, &n_rows, &params)) {
        sb_free(html);
        serve_error(sc, 500);
        return;
    }
    size_t len = 0;
    void *bytes = report_convert(rep, n_rows, (const char *)html.items, ext,
                                 &len);
    sb_free(html);
    if (!bytes) {
        serve_error(sc, 502); // soffice failed/timed out -- logged above
        return;
    }
    http_render_response_attachment(
        sc,
        is_pdf ? "application/pdf"
               : "application/vnd.openxmlformats-officedocument."
                 "wordprocessingml.document",
        temp_sprintf("%s.%s", rep->id, is_pdf ? "pdf" : "docx"),
        (String_View) { .data = bytes, .count = len });
    free(bytes);
}
