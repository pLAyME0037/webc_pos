#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "src/platform/platform.h"

#include "dashboard.h"
#include "src/db/db.h"

// Phase 14 role workspaces: the loader behind /dashboard. sqlite and mysql
// share every query text below (positional ? placeholders, portable
// substr/CASE/COALESCE); only the postgres stub needs $1..$n.
#define Q_DIA(sqm, pg) [SQL_SQLITE] = sqm, [SQL_MYSQL] = sqm, [SQL_POSTGRES] = pg

#define DAY_SECS 86400
#define BAR_H    72
// Fixed POS rate: 4,000.00 KHR per 1 USD -> fx_rate_x100 = 400000
// (src/pos/sale.c:42; exchange_rates seeds the same number). The chart
// converts riel spending into house $ units with it so both bar series
// share one scale.
#define POS_USD_KHR_X100 400000
// Growth sparkline geometry: 100x28 user units, mid = flat growth,
// +/-100% maps to +/-12 units from the midline.
#define SPARK_W   100.0
#define SPARK_H   28
#define SPARK_MID 14.0
#define SPARK_AMP 12.0

// ---------------------------------------------------------------------------
// Tiny helpers (strings are formatted once, the template only STR()s them)
// ---------------------------------------------------------------------------

static void iso_day(char *out /* 11 */, time_t t) {
    struct tm tmv;
    gmtime_r(&t, &tmv);
    strftime(out, 11, "%Y-%m-%d", &tmv);
}

static bool parse_fixed_digits(const char *s, size_t n, int *out) {
    int v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return true;
}

// "YYYY-MM-DDTHH:MM..." (stored UTC) -> shop-local "HH:MM" for the two
// clock displays (recent orders time, open-since). Bad/short input -> "-".
static void local_hm(const char *iso, char *out, size_t n) {
    int y, mo, d, h, mi;
    if (iso && strlen(iso) >= 16
        && iso[4] == '-' && iso[7] == '-' && iso[10] == 'T' && iso[13] == ':'
        && parse_fixed_digits(iso, 4, &y)
        && parse_fixed_digits(iso + 5, 2, &mo)
        && parse_fixed_digits(iso + 8, 2, &d)
        && parse_fixed_digits(iso + 11, 2, &h)
        && parse_fixed_digits(iso + 14, 2, &mi)
        && mo >= 1 && mo <= 12 && d >= 1 && d <= 31
        && h >= 0 && h <= 23 && mi >= 0 && mi <= 59) {
        struct tm utc = {0};
        utc.tm_year = y - 1900;
        utc.tm_mon  = mo - 1;
        utc.tm_mday = d;
        utc.tm_hour = h;
        utc.tm_min  = mi;
        utc.tm_isdst = -1;
        time_t ep = timegm(&utc);
        struct tm loc = {0};
        if (ep != (time_t)-1 && localtime_r(&ep, &loc) != NULL) {
            snprintf(out, n, "%02d:%02d", loc.tm_hour, loc.tm_min);
            return;
        }
    }
    snprintf(out, n, "-");
}

static void money(char *buf, size_t n, double v) {
    snprintf(buf, n, "%.2f $", v);
}

// Riel (no decimals) - lot costs, drawer cash and ledger balances are
// integer minor units of KHR, never dollars.
static void khr(char *buf, size_t n, double v) {
    snprintf(buf, n, "%.0f KHR", v);
}

static double col_double(sql_stmt *stmt, int col) {
    const char *v = sql_col_text(stmt, col);
    return v ? strtod(v, NULL) : 0.0;
}

static Dash_Kpi *next_kpi(Dashboard_Data *ws) {
    Dash_Kpi *k = &ws->kpis[ws->kpi_count++];
    memset(k, 0, sizeof(*k));
    return k;
}

// One attention-queue row. `prem` gates the row on a permission (NULL =
// everyone) so every rendered href answers 200 for THIS role - the DRAFT
// row needs SD.FINANCE, which §4.3 moved off the manager. `hot` tones a
// non-zero count, `cool` a zero one.
static void queue_add(Dashboard_Data *ws, const char *prem,
                      const char *label, long n, const char *href,
                      const char *hot, const char *cool) {
    if (prem != NULL && !auth_has_perm(prem)) return;
    if (ws->queue_count >= (int) (sizeof(ws->queue) / sizeof(ws->queue[0])))
        return;
    Dash_Queue *q = &ws->queue[ws->queue_count++];
    snprintf(q->label, sizeof(q->label), "%s", label);
    snprintf(q->count, sizeof(q->count), "%ld", n);
    q->href = href;
    q->tone_cls = n > 0 ? hot : cool;
}

static void delta_pct(Dash_Kpi *k, double cur, double prev) {
    k->delta_show = 1;
    if (prev <= 0) {
        snprintf(k->delta, sizeof(k->delta), "no prior-period data");
        k->delta_tone = 2;
        return;
    }
    snprintf(k->delta, sizeof(k->delta), "%+.1f%% vs prior 7 days",
             (cur - prev) * 100.0 / prev);
    k->delta_tone = cur >= prev ? 1 : 0;
}

static const char *order_tone(const char *status) {
    if (!status) return "cat:bg-gray-400 cat:text-gray-600";
    if (!strcmp(status, "DELIVERED")) return "cat:bg-green/15 cat:text-green";
    if (!strcmp(status, "CANCELLED")) return "cat:bg-red/15 cat:text-red";
    if (!strcmp(status, "PENDING"))   return "cat:bg-yellow/15 cat:text-yellow";
    if (!strcmp(status, "PACKED"))    return "cat:bg-teal/15 cat:text-teal";
    if (!strcmp(status, "PAID"))      return "cat:bg-blue/15 cat:text-blue";
    if (!strcmp(status, "SHIPPED"))   return "cat:bg-mauve/15 cat:text-mauve";
    return "cat:bg-gray-400 cat:text-gray-600";
}

static const char *deliv_label(const char *status) {
    if (status && !strcmp(status, "pending"))    return "Pending";
    if (status && !strcmp(status, "in_transit")) return "In transit";
    if (status && !strcmp(status, "delivered"))  return "Delivered";
    return status ? status : "-";
}

static const char *deliv_tone(const char *status) {
    if (status && !strcmp(status, "delivered"))  return "cat:bg-green/15 cat:text-green";
    if (status && !strcmp(status, "in_transit")) return "cat:bg-blue/15 cat:text-blue";
    if (status && !strcmp(status, "pending"))    return "cat:bg-yellow/15 cat:text-yellow";
    return "cat:bg-gray-400 cat:text-gray-600";
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

// Daily rollup for the last 14 days (7-day window vs prior 7 + today +
// mine). One GROUP BY instead of a wall of CASE aggregates; the loader
// buckets the (at most 14) rows by date string.
static const char *const q_days[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT substr(created_at, 1, 10), "
               "COALESCE(SUM(CASE WHEN currency_code = 'USD' "
               "THEN total_amount_minor / 100.0 "
               "ELSE total_amount_minor END), 0), COUNT(*), "
               "COALESCE(SUM(CASE WHEN staff_id = ? "
                    "THEN total_amount_minor / 100.0 "
                    "ELSE total_amount_minor END), 0), "
               "SUM(CASE WHEN staff_id = ? THEN 1 ELSE 0 END) "
        "FROM orders "
        "WHERE deleted_at IS NULL "
          "AND substr(created_at, 1, 10) >= ? "
        "GROUP BY 1 ORDER BY 1;",
        "SELECT substr(created_at, 1, 10), "
               "COALESCE(SUM(CASE WHEN currency_code = 'USD' "
               "THEN total_amount_minor / 100.0 "
               "ELSE total_amount_minor END), 0), COUNT(*), "
               "COALESCE(SUM(CASE WHEN staff_id = $1 "
                    "THEN total_amount_minor / 100.0 "
                    "ELSE total_amount_minor END), 0), "
               "SUM(CASE WHEN staff_id = $2 THEN 1 ELSE 0 END) "
        "FROM orders "
        "WHERE deleted_at IS NULL "
          "AND substr(created_at, 1, 10) >= $3 "
        "GROUP BY 1 ORDER BY 1;"
    ),
};

// 7-day revenue vs spending chart (manager + Finance/Owner): order
// totals in house $ units (same formula as q_days), sales COGS frozen
// in riel per order item, and posted EXPENSE ledger lines by business
// date. Three queries merged in C over one 14-day window - the second
// week feeds the "vs prior 7 days" growth chip and the first
// day-over-day sparkline point.
static const char *const q_chart_rev[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT substr(created_at, 1, 10), "
               "COALESCE(SUM(CASE WHEN currency_code = 'USD' "
               "THEN total_amount_minor / 100.0 "
               "ELSE total_amount_minor END), 0) "
        "FROM orders "
        "WHERE deleted_at IS NULL "
          "AND substr(created_at, 1, 10) >= ? "
        "GROUP BY 1;",
        "SELECT substr(created_at, 1, 10), "
               "COALESCE(SUM(CASE WHEN currency_code = 'USD' "
               "THEN total_amount_minor / 100.0 "
               "ELSE total_amount_minor END), 0) "
        "FROM orders "
        "WHERE deleted_at IS NULL "
          "AND substr(created_at, 1, 10) >= $1 "
        "GROUP BY 1;"
    ),
};

static const char *const q_chart_cogs[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT substr(o.created_at, 1, 10), "
               "COALESCE(SUM(oi.cogs_khr), 0) "
        "FROM order_items oi JOIN orders o ON o.id = oi.order_id "
        "WHERE o.deleted_at IS NULL AND oi.deleted_at IS NULL "
          "AND substr(o.created_at, 1, 10) >= ? "
        "GROUP BY 1;",
        "SELECT substr(o.created_at, 1, 10), "
               "COALESCE(SUM(oi.cogs_khr), 0) "
        "FROM order_items oi JOIN orders o ON o.id = oi.order_id "
        "WHERE o.deleted_at IS NULL AND oi.deleted_at IS NULL "
          "AND substr(o.created_at, 1, 10) >= $1 "
        "GROUP BY 1;"
    ),
};

static const char *const q_chart_exp[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT substr(e.entry_date, 1, 10), "
               "COALESCE(SUM(CASE WHEN l.entry_type = 'DEBIT' "
               "THEN l.base_amount_khr ELSE -l.base_amount_khr END), 0) "
        "FROM journal_lines l "
        "JOIN journal_entries e ON e.id = l.journal_entry_id "
        "JOIN chart_of_accounts a ON a.id = l.account_id "
        "WHERE e.status = 'POSTED' AND a.account_type = 'EXPENSE' "
          "AND substr(e.entry_date, 1, 10) >= ? "
        "GROUP BY 1;",
        "SELECT substr(e.entry_date, 1, 10), "
               "COALESCE(SUM(l.base_amount_khr), 0) "
        "FROM journal_lines l "
        "JOIN journal_entries e ON e.id = l.journal_entry_id "
        "JOIN chart_of_accounts a ON a.id = l.account_id "
        "WHERE e.status = 'POSTED' AND a.account_type = 'EXPENSE' "
          "AND substr(e.entry_date, 1, 10) >= $1 "
        "GROUP BY 1;"
    ),
};

// Live ops counters for the attention line + queue: low stock, out of
// stock, open shifts, stale open shifts, pending orders, unapproved
// shifts, pending deliveries, unseen alerts, DRAFT journal entries. One
// row of scalar subqueries (the queue reads all nine).
static const char *const q_counts[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT "
        "(SELECT COUNT(*) FROM inventory_stocks "
          "WHERE deleted_at IS NULL AND quantity_milli <= min_threshold_milli), "
        "(SELECT COUNT(*) FROM inventory_stocks "
          "WHERE deleted_at IS NULL AND quantity_milli <= 0), "
        "(SELECT COUNT(*) FROM pos_shifts "
          "WHERE closed_at IS NULL), "
        "(SELECT COUNT(*) FROM pos_shifts "
          "WHERE closed_at IS NULL "
           "AND substr(opened_at, 1, 10) < ?), "
        "(SELECT COUNT(*) FROM orders "
          "WHERE deleted_at IS NULL AND order_status_dict_id = 'PENDING'), "
        "(SELECT COUNT(*) FROM pos_shifts WHERE status = 'SUBMITTED'), "
        "(SELECT COUNT(*) FROM deliveries "
          "WHERE deleted_at IS NULL AND delivery_status = 'pending'), "
        "(SELECT COUNT(*) FROM system_alerts "
          "WHERE deleted_at IS NULL AND is_seen = 0), "
        "(SELECT COUNT(*) FROM journal_entries WHERE status = 'DRAFT');",
        "SELECT "
        "(SELECT COUNT(*) FROM inventory_stocks "
          "WHERE deleted_at IS NULL AND quantity_milli <= min_threshold_milli), "
        "(SELECT COUNT(*) FROM inventory_stocks "
          "WHERE deleted_at IS NULL AND quantity_milli <= 0), "
        "(SELECT COUNT(*) FROM pos_shifts "
          "WHERE closed_at IS NULL), "
        "(SELECT COUNT(*) FROM pos_shifts "
          "WHERE closed_at IS NULL "
           "AND substr(opened_at, 1, 10) < $1), "
        "(SELECT COUNT(*) FROM orders "
          "WHERE deleted_at IS NULL AND order_status_dict_id = 'PENDING'), "
        "(SELECT COUNT(*) FROM pos_shifts WHERE status = 'SUBMITTED'), "
        "(SELECT COUNT(*) FROM deliveries "
          "WHERE deleted_at IS NULL AND delivery_status = 'pending'), "
        "(SELECT COUNT(*) FROM system_alerts "
          "WHERE deleted_at IS NULL AND is_seen = 0), "
        "(SELECT COUNT(*) FROM journal_entries WHERE status = 'DRAFT');"
    ),
};

// Recent orders (store-wide; the counter variant filters to my staff row).
// Status rides the dictionary label, the raw dict id picks the tone.
#define Q_RECENT(WHERE) \
    "SELECT o.order_number, o.created_at, " \
           "CASE WHEN o.currency_code = 'USD' " \
           "THEN o.total_amount_minor / 100.0 " \
           "ELSE o.total_amount_minor END, " \
           "o.order_status_dict_id, COALESCE(d.label, ''), " \
           "COALESCE((SELECT u.name FROM users u WHERE u.id = s.user_id), '') " \
    "FROM orders o " \
    "LEFT JOIN dictionaries d ON d.id = o.order_status_dict_id " \
                            "AND d.deleted_at IS NULL " \
    "LEFT JOIN staff s ON s.id = o.staff_id AND s.deleted_at IS NULL " \
    "WHERE o.deleted_at IS NULL " WHERE \
    "ORDER BY o.created_at DESC LIMIT 8;"

static const char *const q_recent[SQL_LANG_COUNT] = {
    Q_DIA(Q_RECENT(""), Q_RECENT("")),
};

static const char *const q_recent_mine[SQL_LANG_COUNT] = {
    Q_DIA(Q_RECENT("AND o.staff_id = ? "),
          Q_RECENT("AND o.staff_id = $1 ")),
};

// My open shift (counter workspace): the seeded cashier owns one.
static const char *const q_shift[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT s.opened_at, s.opening_khr, COALESCE(o.ou_name, '') "
        "FROM pos_shifts s "
        "LEFT JOIN org_units o ON o.id = s.org_unit_id "
                             "AND o.deleted_at IS NULL "
        "WHERE s.staff_id = ? AND s.closed_at IS NULL "
        "ORDER BY s.opened_at DESC LIMIT 1;",
        "SELECT s.opened_at, s.opening_khr, COALESCE(o.ou_name, '') "
        "FROM pos_shifts s "
        "LEFT JOIN org_units o ON o.id = s.org_unit_id "
                             "AND o.deleted_at IS NULL "
        "WHERE s.staff_id = $1 AND s.closed_at IS NULL "
        "ORDER BY s.opened_at DESC LIMIT 1;"
    ),
};

static const char *const q_open_shifts[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT COUNT(*) FROM pos_shifts "
        "WHERE closed_at IS NULL;",
        "SELECT COUNT(*) FROM pos_shifts "
        "WHERE closed_at IS NULL;"
    ),
};

// ---- Finance/Owner workspace (kind 4, wiki/finance.md 4.4) ---------------

// Cash position: signed balance of each drawer account in its OWN
// currency (amount_minor), POSTED lines only - COA_1010 riel,
// COA_1011 USD cents.
static const char *const q_cash[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT l.account_id, l.currency_code, "
               "SUM(CASE WHEN l.entry_type = 'DEBIT' "
                   "THEN l.amount_minor ELSE -l.amount_minor END) "
        "FROM journal_lines l "
        "JOIN journal_entries e ON e.id = l.journal_entry_id "
        "WHERE e.status = 'POSTED' "
          "AND l.account_id IN ('COA_1010', 'COA_1011') "
        "GROUP BY l.account_id, l.currency_code;",
        "SELECT l.account_id, l.currency_code, "
               "SUM(CASE WHEN l.entry_type = 'DEBIT' "
                   "THEN l.amount_minor ELSE -l.amount_minor END) "
        "FROM journal_lines l "
        "JOIN journal_entries e ON e.id = l.journal_entry_id "
        "WHERE e.status = 'POSTED' "
          "AND l.account_id IN ('COA_1010', 'COA_1011') "
        "GROUP BY l.account_id, l.currency_code;"
    ),
};

// Balanced chip: the signed KHR sum over every POSTED line - 0 means
// debits == credits across the whole ledger.
static const char *const q_balance[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT COALESCE(SUM(CASE WHEN l.entry_type = 'DEBIT' "
                   "THEN l.base_amount_khr ELSE -l.base_amount_khr END), 0) "
        "FROM journal_lines l "
        "JOIN journal_entries e ON e.id = l.journal_entry_id "
        "WHERE e.status = 'POSTED';",
        "SELECT COALESCE(SUM(CASE WHEN l.entry_type = 'DEBIT' "
                   "THEN l.base_amount_khr ELSE -l.base_amount_khr END), 0) "
        "FROM journal_lines l "
        "JOIN journal_entries e ON e.id = l.journal_entry_id "
        "WHERE e.status = 'POSTED';"
    ),
};

// AP/AR falling due inside the next 7 days (today..today+7 inclusive),
// open money only - the same base-KHR arithmetic the aging reports use.
static const char *const q_ar_due[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT COALESCE(SUM(base_total_khr - collected_khr), 0) "
        "FROM ar_invoices "
        "WHERE status IN ('OPEN', 'PARTIAL') "
          "AND due_date >= ? AND due_date <= ?;",
        "SELECT COALESCE(SUM(base_total_khr - collected_khr), 0) "
        "FROM ar_invoices "
        "WHERE status IN ('OPEN', 'PARTIAL') "
          "AND due_date >= $1 AND due_date <= $2;"
    ),
};

static const char *const q_ap_due[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT COALESCE(SUM(base_total_khr - paid_khr), 0) "
        "FROM vendor_bills "
        "WHERE status IN ('APPROVED', 'PARTIAL') "
          "AND due_date >= ? AND due_date <= ?;",
        "SELECT COALESCE(SUM(base_total_khr - paid_khr), 0) "
        "FROM vendor_bills "
        "WHERE status IN ('APPROVED', 'PARTIAL') "
          "AND due_date >= $1 AND due_date <= $2;"
    ),
};

// Current fiscal period (id feeds the burn query, status the chip).
static const char *const q_period[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT id, status FROM fiscal_periods WHERE period_code = ?;",
        "SELECT id, status FROM fiscal_periods WHERE period_code = $1;"
    ),
};

// Budget burn: the current period's caps vs POSTED expense debits booked
// into it. No seeded budgets -> cap 0, the template says "no budget".
static const char *const q_burn[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT COALESCE((SELECT SUM(b.cap_khr) FROM budgets b "
                         "WHERE b.period_id = ?), 0), "
               "COALESCE((SELECT SUM(l.base_amount_khr) "
                         "FROM journal_lines l "
                         "JOIN journal_entries e "
                              "ON e.id = l.journal_entry_id "
                         "JOIN chart_of_accounts a ON a.id = l.account_id "
                         "WHERE e.period_id = ? AND e.status = 'POSTED' "
                           "AND a.account_type = 'EXPENSE' "
                           "AND l.entry_type = 'DEBIT'), 0);",
        "SELECT COALESCE((SELECT SUM(b.cap_khr) FROM budgets b "
                         "WHERE b.period_id = $1), 0), "
               "COALESCE((SELECT SUM(l.base_amount_khr) "
                         "FROM journal_lines l "
                         "JOIN journal_entries e "
                              "ON e.id = l.journal_entry_id "
                         "JOIN chart_of_accounts a ON a.id = l.account_id "
                         "WHERE e.period_id = $2 AND e.status = 'POSTED' "
                           "AND a.account_type = 'EXPENSE' "
                           "AND l.entry_type = 'DEBIT'), 0);"
    ),
};

// Manager stock widgets (links into the 4.1 reports): live FIFO lot
// value in riel, and this month's explicit SHRINKAGE cost.
static const char *const q_fifo[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT COALESCE(SUM(qty_remaining_milli * unit_cost_khr), 0) "
        "FROM stock_cost_lots WHERE qty_remaining_milli > 0;",
        "SELECT COALESCE(SUM(qty_remaining_milli * unit_cost_khr), 0) "
        "FROM stock_cost_lots WHERE qty_remaining_milli > 0;"
    ),
};

static const char *const q_shrink[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT COALESCE(SUM(total_cost_khr), 0) FROM stock_ledger "
        "WHERE reference_type = 'SHRINKAGE' AND created_at >= ?;",
        "SELECT COALESCE(SUM(total_cost_khr), 0) FROM stock_ledger "
        "WHERE reference_type = 'SHRINKAGE' AND created_at >= $1;"
    ),
};

// Driver run: status counts + the assignment queue (pending first).
static const char *const q_del_counts[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT delivery_status, COUNT(*) FROM deliveries "
        "WHERE driver_staff_id = ? AND deleted_at IS NULL "
          "AND delivery_status <> 'cancelled' "
        "GROUP BY delivery_status;",
        "SELECT delivery_status, COUNT(*) FROM deliveries "
        "WHERE driver_staff_id = $1 AND deleted_at IS NULL "
          "AND delivery_status <> 'cancelled' "
        "GROUP BY delivery_status;"
    ),
};

static const char *const q_del_list[SQL_LANG_COUNT] = {
    Q_DIA(
        "SELECT d.delivery_status, d.recipient_name, d.recipient_phone, "
               "d.delivery_address, COALESCE(o.order_number, '') "
        "FROM deliveries d "
        "LEFT JOIN orders o ON o.id = d.order_id "
        "WHERE d.driver_staff_id = ? AND d.deleted_at IS NULL "
          "AND d.delivery_status <> 'cancelled' "
        "ORDER BY CASE d.delivery_status "
                 "WHEN 'pending' THEN 0 WHEN 'in_transit' THEN 1 ELSE 2 END, "
                 "COALESCE(d.dispatched_at, '') DESC "
        "LIMIT 12;",
        "SELECT d.delivery_status, d.recipient_name, d.recipient_phone, "
               "d.delivery_address, COALESCE(o.order_number, '') "
        "FROM deliveries d "
        "LEFT JOIN orders o ON o.id = d.order_id "
        "WHERE d.driver_staff_id = $1 AND d.deleted_at IS NULL "
          "AND d.delivery_status <> 'cancelled' "
        "ORDER BY CASE d.delivery_status "
                 "WHEN 'pending' THEN 0 WHEN 'in_transit' THEN 1 ELSE 2 END, "
                 "COALESCE(d.dispatched_at, '') DESC "
        "LIMIT 12;"
    ),
};

// ---------------------------------------------------------------------------
// Loader
// ---------------------------------------------------------------------------

void dashboard_load(Dashboard_Data *ws, const Auth_User *au) {
    memset(ws, 0, sizeof(*ws));
    ws->role_cls = "cat:bg-gray-400 cat:text-gray-600 cat:border-gray-300";
    ws->attention_href = "";
    ws->attention_cls = "cat:border-green cat:bg-green/10 cat:text-green";
    ws->period_tone = "cat:bg-gray-400 cat:text-gray-600";
    snprintf(ws->attention, sizeof(ws->attention),
             "All clear - nothing needs attention");

    time_t now = time(NULL);
    char today[11];
    iso_day(today, now);   // UTC day keys - matches SQL substr(created_at)
    struct tm tmv;
    // Header date is what the staff reads on the wall: local day.
    localtime_r(&now, &tmv);
    strftime(ws->date_human, sizeof(ws->date_human), "%a %d %b %Y", &tmv);
    snprintf(ws->greeting, sizeof(ws->greeting), "Good day, %s",
             (au && au->name && au->name[0]) ? au->name : "staff");
    snprintf(ws->role_label, sizeof(ws->role_label), "%s",
             (au && au->role && au->role[0]) ? au->role : "No role");
    snprintf(ws->workspace, sizeof(ws->workspace), "Workspace");

    // Workspace dispatch: role_code decides the center. No role (or no
    // session - only reachable for a soft-deleted account, the auth gate
    // already blocks guests) gets the generic welcome and no queries.
    const char *rc = (au && au->role_code) ? au->role_code : "";
    if (!strcmp(rc, "SD-MANAGER")) {
        ws->kind = 0;
        ws->role_cls = "cat:bg-lavender/15 cat:text-lavender cat:border-lavender/40";
        snprintf(ws->workspace, sizeof(ws->workspace), "Manager workspace");
    } else if (!strcmp(rc, "SD-CASHIER")) {
        ws->kind = 1;
        ws->role_cls = "cat:bg-blue/15 cat:text-blue cat:border-blue/40";
        snprintf(ws->workspace, sizeof(ws->workspace), "Counter workspace");
    } else if (!strcmp(rc, "SD-DRIVER")) {
        ws->kind = 2;
        ws->role_cls = "cat:bg-peach/15 cat:text-peach cat:border-peach/40";
        snprintf(ws->workspace, sizeof(ws->workspace), "Delivery workspace");
    } else if (!strcmp(rc, "SD-FINANCE") || !strcmp(rc, "SD-OWNER")) {
        // wiki/finance.md 4.4: one kind for both bookkeeping roles - the
        // owner adds SD.AUDIT on top, which only widens the queue rows.
        ws->kind = 4;
        ws->role_cls = "cat:bg-green/15 cat:text-green cat:border-green/40";
        snprintf(ws->workspace, sizeof(ws->workspace), "%s",
                 !strcmp(rc, "SD-OWNER") ? "Owner workspace"
                                         : "Finance workspace");
    } else {
        ws->kind = 3;
        return;
    }

    db_t *db = open_webc_db();
    if (!db) return;  // struct stays valid: empty but well-formed center

    long low = 0, out0 = 0, stale = 0, pending = 0;
    long submitted = 0, pend_deliv = 0, unread = 0, drafts = 0;
    if (ws->kind != 2) {
        sql_stmt stmt = {0};
        if (sql_prepare(db, q_counts[db->lang], &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(today)))) {
            if (sql_step(&stmt) == SQL_ROW) {
                low    = sql_col_int64(&stmt, 0);
                out0   = sql_col_int64(&stmt, 1);
                stale  = sql_col_int64(&stmt, 3);
                pending = sql_col_int64(&stmt, 4);
                submitted  = sql_col_int64(&stmt, 5);
                pend_deliv = sql_col_int64(&stmt, 6);
                unread     = sql_col_int64(&stmt, 7);
                drafts     = sql_col_int64(&stmt, 8);
            }
        }
        sql_finalize(&stmt);
        ws->out_of_stock = (int) out0;
    }

    // ---- driver: assigned deliveries (before the KPI strip reads them) ---
    if (ws->kind == 2 && au->staff_id && au->staff_id[0]) {
        sql_val staff_val = SQL_SV(sv_from_cstr(au->staff_id));
        sql_stmt stmt = {0};
        if (sql_prepare(db, q_del_counts[db->lang], &stmt)
            && sql_bind(&stmt, 1, staff_val)) {
            while (sql_step(&stmt) == SQL_ROW) {
                const char *s = sql_col_text(&stmt, 0);
                long n = sql_col_int64(&stmt, 1);
                if (s && !strcmp(s, "pending"))    ws->del_pending = (int) n;
                else if (s && !strcmp(s, "in_transit")) ws->del_transit = (int) n;
                else if (s && !strcmp(s, "delivered"))  ws->del_done = (int) n;
            }
        }
        sql_finalize(&stmt);

        if (sql_prepare(db, q_del_list[db->lang], &stmt)
            && sql_bind(&stmt, 1, staff_val)) {
            while (sql_step(&stmt) == SQL_ROW && ws->deliv_count < 12) {
                Dash_Deliv *d = &ws->delivs[ws->deliv_count++];
                const char *s = sql_col_text(&stmt, 0);
                const char *v;
                snprintf(d->status, sizeof(d->status), "%s", deliv_label(s));
                d->tone_cls = deliv_tone(s);
                v = sql_col_text(&stmt, 1);
                snprintf(d->recipient, sizeof(d->recipient), "%s",
                         (v && v[0]) ? v : "-");
                v = sql_col_text(&stmt, 2);
                snprintf(d->phone, sizeof(d->phone), "%s",
                         (v && v[0]) ? v : "-");
                v = sql_col_text(&stmt, 3);
                snprintf(d->note, sizeof(d->note), "%s",
                         (v && v[0]) ? v : "-");
                v = sql_col_text(&stmt, 4);
                snprintf(d->number, sizeof(d->number), "%s",
                         (v && v[0]) ? v : "-");
            }
        }
        sql_finalize(&stmt);
    }

    // ---- 14-day rollup (manager + counter) -------------------------------
    struct Day_Row { char d[11]; double sales, mine_sales; long n, mine_n; };
    struct Day_Row drows[16];
    int ndays = 0;
    double s7 = 0, p7 = 0, s_today = 0, mine7 = 0;
    long n7 = 0, pn7 = 0, n_today = 0, mn7 = 0;

    if (ws->kind == 0 || ws->kind == 1) {
        char w14[11];
        iso_day(w14, now - 13 * DAY_SECS);
        sql_val staff_val = (au->staff_id && au->staff_id[0])
            ? SQL_SV(sv_from_cstr(au->staff_id)) : SQL_NIL();
        sql_stmt stmt = {0};
        if (sql_prepare(db, q_days[db->lang], &stmt)
            && sql_bind(&stmt, 1, staff_val)
            && sql_bind(&stmt, 2, staff_val)
            && sql_bind(&stmt, 3, SQL_SV(sv_from_cstr(w14)))) {
            while (sql_step(&stmt) == SQL_ROW && ndays < 16) {
                struct Day_Row *r = &drows[ndays];
                const char *d = sql_col_text(&stmt, 0);
                snprintf(r->d, sizeof(r->d), "%s", d ? d : "");
                r->sales     = col_double(&stmt, 1);
                r->n         = sql_col_int64(&stmt, 2);
                r->mine_sales = col_double(&stmt, 3);
                r->mine_n    = sql_col_int64(&stmt, 4);
                ndays++;
            }
        }
        sql_finalize(&stmt);

        for (int i = 0; i < 14; ++i) {
            char d[11];
            iso_day(d, now - (time_t) i * DAY_SECS);
            const struct Day_Row *r = NULL;
            for (int j = 0; j < ndays; ++j)
                if (!strcmp(drows[j].d, d)) { r = &drows[j]; break; }
            if (!r) continue;
            if (i <= 6) {
                s7 += r->sales; n7 += r->n;
                mine7 += r->mine_sales; mn7 += r->mine_n;
            } else {
                p7 += r->sales; pn7 += r->n;
            }
            if (i == 0) { s_today = r->sales; n_today = r->n; }
        }
    }

    // ---- KPI strip --------------------------------------------------------
    // Every KPI carries an href (wiki/finance.md 4.4: no KPI without a
    // destination) - each link answers 200 for this role.
    if (ws->kind == 0) {
        Dash_Kpi *k = next_kpi(ws);
        k->label = "Net sales (7d)";
        money(k->value, sizeof(k->value), s7);
        delta_pct(k, s7, p7);
        k->href = "/reports/sales_summary.html";

        k = next_kpi(ws);
        k->label = "Transactions (7d)";
        snprintf(k->value, sizeof(k->value), "%ld", n7);
        delta_pct(k, (double) n7, (double) pn7);
        k->href = "/reports/daily_orders.html";

        k = next_kpi(ws);
        k->label = "Avg basket (7d)";
        money(k->value, sizeof(k->value), n7 > 0 ? s7 / n7 : 0);
        delta_pct(k, n7 > 0 ? s7 / n7 : 0, pn7 > 0 ? p7 / pn7 : 0);
        k->href = "/reports/sales_summary.html";

        k = next_kpi(ws);
        k->label = "Sales today";
        money(k->value, sizeof(k->value), s_today);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "%ld orders", n_today);
        k->href = "/reports/daily_orders.html";

        k = next_kpi(ws);
        k->label = "Low stock";
        snprintf(k->value, sizeof(k->value), "%ld", low);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "at or below minimum");
        k->href = "/pos/stocks?below_min=1";

        k = next_kpi(ws);
        k->label = "Open shifts";
        {
            sql_stmt stmt = {0};
            long open = 0;
            if (sql_prepare(db, q_open_shifts[db->lang], &stmt)
                && sql_step(&stmt) == SQL_ROW) {
                open = sql_col_int64(&stmt, 0);
            }
            sql_finalize(&stmt);
            snprintf(k->value, sizeof(k->value), "%ld", open);
        }
        k->delta_show = 1;
        k->delta_tone = 2;
        if (stale > 0)
            snprintf(k->delta, sizeof(k->delta),
                     "%ld open since an earlier day", stale);
        else
            snprintf(k->delta, sizeof(k->delta), "all opened today");
        k->href = "/pos/shifts";
    } else if (ws->kind == 1) {
        Dash_Kpi *k = next_kpi(ws);
        k->label = "My sales (7d)";
        money(k->value, sizeof(k->value), mine7);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "%ld orders", mn7);
        k->href = "/reports/sales_summary.html";

        k = next_kpi(ws);
        k->label = "My avg basket (7d)";
        money(k->value, sizeof(k->value), mn7 > 0 ? mine7 / mn7 : 0);
        k->href = "/reports/sales_summary.html";

        k = next_kpi(ws);
        k->label = "Team sales today";
        money(k->value, sizeof(k->value), s_today);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "%ld orders", n_today);
        k->href = "/reports/daily_orders.html";

        k = next_kpi(ws);
        k->label = "Out of stock";
        snprintf(k->value, sizeof(k->value), "%ld", out0);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "products unavailable");
        // the counter cannot open /pos/stocks (no SD.STOCK.ADJUST):
        // the report is their200 destination.
        k->href = "/reports/low_stock.html";
    } else if (ws->kind == 2) {
        Dash_Kpi *k = next_kpi(ws);
        k->label = "Pending";
        snprintf(k->value, sizeof(k->value), "%d", ws->del_pending);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "awaiting pickup");
        k->href = "/pos/deliveries";

        k = next_kpi(ws);
        k->label = "In transit";
        snprintf(k->value, sizeof(k->value), "%d", ws->del_transit);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "on the road");
        k->href = "/pos/deliveries?status=in_transit";

        k = next_kpi(ws);
        k->label = "Delivered";
        snprintf(k->value, sizeof(k->value), "%d", ws->del_done);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "completed");
        k->href = "/pos/deliveries?status=delivered";
    } else if (ws->kind == 4) {
        // Finance/Owner workspace KPIs (wiki/finance.md 4.4): cash in
        // both drawer currencies, the DRAFT backlog, money falling due
        // this week, and whether the posted ledger ties.
        char next7[11];
        iso_day(next7, now + 7 * DAY_SECS);
        double cash_k = 0, cash_u = 0, off = 0, ar = 0, ap = 0;
        sql_stmt stmt = {0};

        if (sql_prepare(db, q_cash[db->lang], &stmt)) {
            while (sql_step(&stmt) == SQL_ROW) {
                const char *acct = sql_col_text(&stmt, 0);
                if (acct && !strcmp(acct, "COA_1010"))
                    cash_k = col_double(&stmt, 2);
                else if (acct && !strcmp(acct, "COA_1011"))
                    cash_u = col_double(&stmt, 2);
            }
        }
        sql_finalize(&stmt);
        khr(ws->cash_khr, sizeof(ws->cash_khr), cash_k);
        money(ws->cash_usd, sizeof(ws->cash_usd), cash_u / 100.0);

        if (sql_prepare(db, q_balance[db->lang], &stmt)
            && sql_step(&stmt) == SQL_ROW) {
            off = col_double(&stmt, 0);
        }
        sql_finalize(&stmt);
        if (off == 0)
            snprintf(ws->balance_chip, sizeof(ws->balance_chip), "Balanced");
        else
            snprintf(ws->balance_chip, sizeof(ws->balance_chip),
                     "Off by %.0f KHR", off);

        if (sql_prepare(db, q_ar_due[db->lang], &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(today)))
            && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(next7)))
            && sql_step(&stmt) == SQL_ROW) {
            ar = col_double(&stmt, 0);
        }
        sql_finalize(&stmt);
        khr(ws->ar_due, sizeof(ws->ar_due), ar);

        if (sql_prepare(db, q_ap_due[db->lang], &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(today)))
            && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(next7)))
            && sql_step(&stmt) == SQL_ROW) {
            ap = col_double(&stmt, 0);
        }
        sql_finalize(&stmt);
        khr(ws->ap_due, sizeof(ws->ap_due), ap);

        Dash_Kpi *k = next_kpi(ws);
        k->label = "Cash (KHR)";
        snprintf(k->value, sizeof(k->value), "%s", ws->cash_khr);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "drawer balance");
        k->href = "/reports/balance_sheet.html";

        k = next_kpi(ws);
        k->label = "Cash (USD)";
        snprintf(k->value, sizeof(k->value), "%s", ws->cash_usd);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "drawer balance");
        k->href = "/reports/balance_sheet.html";

        k = next_kpi(ws);
        k->label = "DRAFT entries";
        snprintf(k->value, sizeof(k->value), "%ld", drafts);
        k->delta_show = 1;
        k->delta_tone = drafts > 0 ? 0 : 1;
        snprintf(k->delta, sizeof(k->delta),
                 drafts > 0 ? "waiting to post" : "nothing pending");
        k->href = "/pos/finance?status=DRAFT";

        k = next_kpi(ws);
        k->label = "AR due (7d)";
        snprintf(k->value, sizeof(k->value), "%s", ws->ar_due);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "invoices due this week");
        k->href = "/reports/ar_aging.html";

        k = next_kpi(ws);
        k->label = "AP due (7d)";
        snprintf(k->value, sizeof(k->value), "%s", ws->ap_due);
        k->delta_show = 1;
        k->delta_tone = 2;
        snprintf(k->delta, sizeof(k->delta), "bills due this week");
        k->href = "/reports/ap_aging.html";

        k = next_kpi(ws);
        k->label = "Trial balance";
        snprintf(k->value, sizeof(k->value), "%.39s", ws->balance_chip);
        k->delta_show = 1;
        k->delta_tone = off == 0 ? 1 : 0;
        snprintf(k->delta, sizeof(k->delta),
                 off == 0 ? "debits == credits" : "ledger does not tie");
        k->href = "/reports/trial_balance.html";

        // Current period chip + budget burn bar feed the widget row.
        snprintf(ws->period_code, sizeof(ws->period_code), "%.7s", today);
        char pid_buf[48] = "";
        if (sql_prepare(db, q_period[db->lang], &stmt)
            && sql_bind(&stmt, 1,
                        SQL_SV(sv_from_cstr(ws->period_code)))
            && sql_step(&stmt) == SQL_ROW) {
            const char *v0 = sql_col_text(&stmt, 0);
            const char *v1 = sql_col_text(&stmt, 1);
            snprintf(pid_buf, sizeof(pid_buf), "%s", v0 ? v0 : "");
            snprintf(ws->period_status, sizeof(ws->period_status),
                     "%s", v1 ? v1 : "none");
        }
        sql_finalize(&stmt);
        if (!ws->period_status[0])
            snprintf(ws->period_status, sizeof(ws->period_status), "none");
        if (!strcmp(ws->period_status, "OPEN"))
            ws->period_tone = "cat:bg-green/15 cat:text-green";
        else if (!strcmp(ws->period_status, "LOCKED"))
            ws->period_tone = "cat:bg-yellow/15 cat:text-yellow";

        if (pid_buf[0]) {
            double cap = 0, spent = 0;
            if (sql_prepare(db, q_burn[db->lang], &stmt)
                && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(pid_buf)))
                && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(pid_buf)))
                && sql_step(&stmt) == SQL_ROW) {
                cap = col_double(&stmt, 0);
                spent = col_double(&stmt, 1);
            }
            sql_finalize(&stmt);
            khr(ws->burn_cap, sizeof(ws->burn_cap), cap);
            khr(ws->burn_spent, sizeof(ws->burn_spent), spent);
            ws->burn_has = cap > 0;
            if (cap > 0) {
                int pct = (int) (spent / cap * 100.0);
                ws->burn_pct = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
            }
        }
    }

    // ---- 7-day revenue vs spending chart (manager + Finance/Owner) ------
    // Revenue = order totals in house $ units (same formula as q_days);
    // spending = sales COGS + posted EXPENSE ledger lines, riel converted
    // at the fixed POS rate so both series share ONE scale. The growth
    // sparkline plots day-over-day revenue change; every point has its
    // prior day inside the 14-day window.
    if (ws->kind == 0 || ws->kind == 4) {
        char w14[11], keys[14][11];
        iso_day(w14, now - 13 * DAY_SECS);
        for (int i = 0; i < 14; ++i)
            iso_day(keys[i], now - (time_t) i * DAY_SECS);

        double rev[14] = {0}, spend[14] = {0};
        sql_stmt stmt = {0};

        // pass 0 revenue ($), pass 1 COGS (riel), pass 2 expenses (riel)
        for (int pass = 0; pass < 3; ++pass) {
            const char *q = pass == 0 ? q_chart_rev[db->lang]
                         : pass == 1 ? q_chart_cogs[db->lang]
                                     : q_chart_exp[db->lang];
            double *dst = pass == 0 ? rev : spend;
            if (sql_prepare(db, q, &stmt)
                && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(w14)))) {
                while (sql_step(&stmt) == SQL_ROW) {
                    const char *d = sql_col_text(&stmt, 0);
                    double v = col_double(&stmt, 1);
                    if (!d) continue;
                    for (int i = 0; i < 14; ++i) {
                        if (!strcmp(d, keys[i])) {
                            if (pass == 2) dst[i] += v; else dst[i] = v;
                            break;
                        }
                    }
                }
            }
            sql_finalize(&stmt);
        }

        // riel spending -> house $ units (shared bar scale)
        for (int i = 0; i < 14; ++i)
            spend[i] = spend[i] * 100.0 / POS_USD_KHR_X100;

        double r7 = 0, r_prev = 0, sp7 = 0, maxv = 0;
        for (int i = 0; i < 7; ++i) { r7 += rev[i]; sp7 += spend[i]; }
        for (int i = 7; i < 14; ++i) r_prev += rev[i];
        for (int i = 0; i < 7; ++i) {
            if (rev[i] > maxv) maxv = rev[i];
            if (spend[i] > maxv) maxv = spend[i];
        }

        char *pts = ws->chart_pts;
        size_t left = sizeof(ws->chart_pts);
        for (int i = 0; i < 7; ++i) {
            int ci = 6 - i;   // chart index 0 = oldest, 6 = today
            snprintf(ws->chart[i].day, sizeof(ws->chart[i].day),
                     "%c%c/%c%c", keys[ci][8], keys[ci][9],
                     keys[ci][5], keys[ci][6]);
            money(ws->chart[i].revenue, sizeof(ws->chart[i].revenue),
                  rev[ci]);
            money(ws->chart[i].spending, sizeof(ws->chart[i].spending),
                  spend[ci]);

            ws->chart[i].rev_h = 0;
            if (rev[ci] > 0) {
                int h = maxv > 0 ? (int) (rev[ci] / maxv * BAR_H) : BAR_H;
                ws->chart[i].rev_h = h < 2 ? 2 : h;
            }
            ws->chart[i].spend_h = 0;
            if (spend[ci] > 0) {
                int h = maxv > 0 ? (int) (spend[ci] / maxv * BAR_H) : BAR_H;
                ws->chart[i].spend_h = h < 2 ? 2 : h;
            }

            // day-over-day revenue growth -> sparkline point + tooltip
            double prev = rev[ci + 1], g_y;
            if (prev <= 0) {
                g_y = rev[ci] > 0 ? 100 : 0;
                snprintf(ws->chart[i].growth_s, sizeof(ws->chart[i].growth_s),
                         "%s", rev[ci] > 0 ? "new" : "0%");
            } else {
                double g = (rev[ci] - prev) / prev * 100.0;
                snprintf(ws->chart[i].growth_s, sizeof(ws->chart[i].growth_s),
                         "%+.0f%%", g);
                g_y = g > 100 ? 100 : (g < -100 ? -100 : g);
            }
            double y = SPARK_MID - g_y / 100.0 * SPARK_AMP;
            int n = snprintf(pts, left, "%s%.1f,%.1f", i ? " " : "",
                             i * (SPARK_W / 6.0), y);
            if (n < 0 || (size_t) n >= left) break;
            pts += n;
            left -= (size_t) n;
        }

        money(ws->chart_rev_sum, sizeof(ws->chart_rev_sum), r7);
        money(ws->chart_spend_sum, sizeof(ws->chart_spend_sum), sp7);
        double net = r7 - sp7;
        money(ws->chart_net, sizeof(ws->chart_net), net);
        ws->chart_net_tone = net >= 0 ? 1 : 0;

        if (r_prev <= 0) {
            snprintf(ws->chart_growth, sizeof(ws->chart_growth),
                     "no prior-period data");
            ws->chart_growth_tone = 2;
        } else {
            snprintf(ws->chart_growth, sizeof(ws->chart_growth),
                     "%+.1f%% vs prior 7 days", (r7 - r_prev) * 100.0 / r_prev);
            ws->chart_growth_tone = r7 >= r_prev ? 1 : 0;
        }
    }

    // ---- attention queue (manager + Finance/Owner; wiki/finance.md 4.4)
    // The manager's single attention line becomes this list: one row per
    // risk, each a deep link to the pre-filtered page, each gated on the
    // permission that opens that page (so every rendered href answers
    // 200 for THIS role - the DRAFT row needs SD.FINANCE, which 4.3
    // moved off the manager).
    if (ws->kind == 0 || ws->kind == 4) {
        const char *red = "cat:border-red cat:bg-red/10 cat:text-red";
        const char *yel = "cat:border-yellow cat:bg-yellow/10 cat:text-yellow";
        const char *blu = "cat:border-blue cat:bg-blue/10 cat:text-blue";
        const char *grn = "cat:border-green cat:bg-green/10 cat:text-green";
        queue_add(ws, "SD.STOCK.ADJUST", "Products at/below minimum", low,
                  "/pos/stocks?below_min=1", red, grn);
        queue_add(ws, "SD.STOCK.ADJUST", "Products out of stock", out0,
                  "/pos/stocks?out=1", red, grn);
        queue_add(ws, "SD.SELL", "Shifts awaiting approval", submitted,
                  "/pos/shifts?status=SUBMITTED", yel, grn);
        queue_add(ws, "SD.SELL", "Deliveries pending", pend_deliv,
                  "/pos/deliveries?status=pending", yel, grn);
        queue_add(ws, "SD.AUDIT", "Alerts unseen", unread,
                  "/pos/alerts?unread=1", yel, grn);
        queue_add(ws, "SD.FINANCE", "Journal entries in DRAFT", drafts,
                  "/pos/finance?status=DRAFT", blu, grn);
    }

    // ---- manager stock widgets (links into the 4.1 reports) -----------
    if (ws->kind == 0) {
        sql_stmt stmt = {0};
        double fifo = 0, shr = 0;
        if (sql_prepare(db, q_fifo[db->lang], &stmt)
            && sql_step(&stmt) == SQL_ROW) {
            fifo = col_double(&stmt, 0);
        }
        sql_finalize(&stmt);
        char mstart[12];
        snprintf(mstart, sizeof(mstart), "%.7s-01", today);
        if (sql_prepare(db, q_shrink[db->lang], &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(mstart)))
            && sql_step(&stmt) == SQL_ROW) {
            shr = col_double(&stmt, 0);
        }
        sql_finalize(&stmt);
        khr(ws->fifo_value, sizeof(ws->fifo_value), fifo);
        // shrinkage rows carry a negative cost: show the magnitude.
        khr(ws->shrinkage, sizeof(ws->shrinkage), shr < 0 ? -shr : shr);
        ws->reorder_count = (int) low;
    }

    // ---- attention line (counter + driver only; the manager and the
    // Finance/Owner rows above replaced the manager's single line) ------
    if (ws->kind == 1) {
        if (out0 > 0) {
            ws->attention_cls = "cat:border-yellow cat:bg-yellow/10 cat:text-yellow";
            snprintf(ws->attention, sizeof(ws->attention),
                     "%ld products out of stock", out0);
        } else if (pending > 0) {
            ws->attention_cls = "cat:border-yellow cat:bg-yellow/10 cat:text-yellow";
            ws->attention_href = "/pos/orders";
            snprintf(ws->attention, sizeof(ws->attention),
                     "%ld orders pending in the queue", pending);
        }
    } else if (ws->kind == 2 && ws->del_pending > 0) {
        ws->attention_cls = "cat:border-yellow cat:bg-yellow/10 cat:text-yellow";
        snprintf(ws->attention, sizeof(ws->attention),
                 "%d deliveries awaiting pickup", ws->del_pending);
    }

    // ---- recent orders (manager: store, counter: mine) -------------------
    if (ws->kind == 0 || ws->kind == 1) {
        sql_stmt stmt = {0};
        bool mine = ws->kind == 1;
        const char *q = mine ? q_recent_mine[db->lang] : q_recent[db->lang];
        bool ok = sql_prepare(db, q, &stmt);
        if (ok && mine) {
            ok = sql_bind(&stmt, 1,
                          (au->staff_id && au->staff_id[0])
                              ? SQL_SV(sv_from_cstr(au->staff_id))
                              : SQL_NIL());
        }
        if (ok) {
            while (sql_step(&stmt) == SQL_ROW && ws->recent_count < 8) {
                Dash_Order *o = &ws->recent[ws->recent_count++];
                const char *v;
                v = sql_col_text(&stmt, 0);
                snprintf(o->number, sizeof(o->number), "%s",
                         (v && v[0]) ? v : "-");
                v = sql_col_text(&stmt, 1);
                local_hm(v, o->time, sizeof(o->time));
                money(o->total, sizeof(o->total), col_double(&stmt, 2));
                const char *sid = sql_col_text(&stmt, 3);
                v = sql_col_text(&stmt, 4);
                snprintf(o->status, sizeof(o->status), "%s",
                         (v && v[0]) ? v : (sid ? sid : "-"));
                o->tone_cls = order_tone(sid);
                const char *f = sql_col_text(&stmt, 5);
                if (f && f[0]) snprintf(o->who, sizeof(o->who), "%s", f);
                else snprintf(o->who, sizeof(o->who), "-");
            }
        }
        sql_finalize(&stmt);
    }

    // ---- counter: my open shift ------------------------------------------
    if (ws->kind == 1 && au->staff_id && au->staff_id[0]) {
        sql_stmt stmt = {0};
        if (sql_prepare(db, q_shift[db->lang], &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(au->staff_id)))
            && sql_step(&stmt) == SQL_ROW) {
            const char *v;
            ws->has_shift = 1;
            v = sql_col_text(&stmt, 0);
            local_hm(v, ws->shift_since, sizeof(ws->shift_since));
            money(ws->shift_cash, sizeof(ws->shift_cash),
                  col_double(&stmt, 1));
            v = sql_col_text(&stmt, 2);
            snprintf(ws->shift_org, sizeof(ws->shift_org), "%s",
                     (v && v[0]) ? v : "-");
        }
        sql_finalize(&stmt);
    }

    db_close(db);
}
