#ifndef SRC_DASHBOARD_H_
#define SRC_DASHBOARD_H_

#include "src/auth/auth.h"

// Phase 14 enterprise role workspaces: /dashboard loads one Dashboard_Data
// and the template renders the center matching the signed-in role -
// kind 0 = manager (KPI strip + attention queue + revenue/spending chart
// + stock widgets + recent orders), kind 1 = counter (my shift + my
// numbers + my recent orders), kind 2 = driver (assigned deliveries run),
// kind 3 = generic welcome (no role, or nobody signed in - no queries
// run), kind 4 = Finance/Owner workspace (wiki/finance.md 4.4: cash
// position, DRAFT entries, balance chip, AP/AR due, period + budget burn
// + the same revenue/spending chart).
// Every string is preformatted for the template; labels, chip classes and
// tones are literal pointers (tailwind scans this file's literals).

typedef struct {
    const char *label;    // static literal
    char        value[40];
    char        delta[64]; // "" + delta_show 0 = hidden
    int         delta_tone; // 0 red, 1 green, 2 neutral
    int         delta_show;
    const char *href;      // NULL = plain card, else the KPI's destination
} Dash_Kpi;

// One attention-queue row (manager + Finance/Owner): a count that
// matches direct SQL and a deep link to the pre-filtered page. Rows the
// signed-in role lacks the permission for are dropped at load time, so
// every rendered href answers 200 for this role.
typedef struct {
    char        label[64];
    char        count[16];
    const char *href;      // literal deep link (?status=..., ?below_min=1)
    const char *tone_cls;  // literal border/bg/text classes
} Dash_Queue;

typedef struct {
    char        number[64];
    char        time[6];   // HH:MM
    char        who[96];
    char        total[32];
    char        status[64]; // Khmer dictionary label
    const char *tone_cls;   // literal tailwind classes
} Dash_Order;

typedef struct {
    char        number[64];
    char        recipient[96];
    char        phone[40];
    char        note[128];  // delivery address
    char        status[32]; // Pending / In transit / Delivered
    const char *tone_cls;
} Dash_Deliv;

typedef struct {
    char        greeting[160];   // "Good day, <name>"
    char        date_human[64];  // "Tue 06 Oct 2026"
    char        role_label[128]; // Khmer role_name, "No role" fallback
    char        workspace[40];   // "Manager workspace" / ... (display text)
    const char *role_cls;        // literal chip classes
    int         kind;            // 0 manager, 1 counter, 2 driver,
                                 // 3 generic, 4 Finance/Owner

    Dash_Kpi    kpis[6];
    int         kpi_count;

    // Attention queue (kind 0 manager, kind 4 Finance/Owner): the old
    // single attention line, one row per risk with its deep link.
    Dash_Queue  queue[6];
    int         queue_count;

    char        attention[200];
    const char *attention_href;  // "" = plain text, no link
    const char *attention_cls;   // literal border/bg/text classes

    // manager stock widgets (wiki/finance.md 4.4) - links into the 4.1
    // reports; values preformatted, KHR by design (lot costs are riel).
    char        fifo_value[40];
    char        shrinkage[40];
    int         reorder_count;

    // Finance/Owner workspace (kind 4)
    char        cash_khr[40];
    char        cash_usd[40];
    char        ar_due[40];
    char        ap_due[40];
    char        balance_chip[48];  // "Balanced" / "Off by N KHR"
    char        period_code[16];   // "2026-12"
    char        period_status[16]; // "OPEN" / "LOCKED" / "none"
    const char *period_tone;       // literal chip classes for the status
    int         burn_pct;          // 0..100 (clamped)
    int         burn_has;          // 0 = no budgets seeded for the period
    char        burn_spent[40];
    char        burn_cap[40];

    // 7-day revenue vs spending chart (kind 0 manager + kind 4
    // Finance/Owner): two bars per day on ONE shared scale, plus a
    // day-over-day revenue growth sparkline. Revenue = order totals in
    // house $ units; spending = sales COGS (order_items.cogs_khr) +
    // posted EXPENSE ledger lines, riel converted at the fixed POS rate
    // (4,000 KHR/USD - src/pos/sale.c). Every string preformatted.
    struct {
        char day[8];             // "dd/mm"
        char revenue[32];        // money()
        char spending[32];       // money()
        char growth_s[12];       // "+12%" / "new" / "0%" (tooltip)
        int  rev_h;              // bar height px (0..BAR_H)
        int  spend_h;
    } chart[7];
    char        chart_pts[160];     // sparkline polyline points, precomputed
    char        chart_rev_sum[32];
    char        chart_spend_sum[32];
    char        chart_net[32];      // revenue - spending
    int         chart_net_tone;     // 0 red, 1 green
    char        chart_growth[64];   // "+x.x% vs prior 7 days"
    int         chart_growth_tone;  // 0 red, 1 green, 2 neutral

    Dash_Order  recent[8];
    int         recent_count;

    // counter workspace
    int         has_shift;
    char        shift_since[8];  // HH:MM
    char        shift_cash[32];
    char        shift_org[96];
    int         out_of_stock;

    // driver workspace
    int         del_pending;
    int         del_transit;
    int         del_done;
    Dash_Deliv  delivs[12];
    int         deliv_count;
} Dashboard_Data;

// Fills `ws` for `au` (NULL = nobody signed in). Workspace-scoped, one
// connection, no writes. Safe to call with a role that needs no queries.
void dashboard_load(Dashboard_Data *ws, const Auth_User *au);

#endif // SRC_DASHBOARD_H_
