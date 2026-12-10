#include "sale.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "third_party/nob/nob.h"
#include "src/auth/auth.h"
#include "src/db/db.h"
#include "src/http/utils.h"
#include "src/pos/pos_util.h"
#include "src/core/audit.h"
#include "src/layout/header.h"
#include "src/layout/footer.h"
#include "src/core/webc_template.h"

// =========================================================================
// /pos/sale: dedicated in-store POS sale. The cashier finds products with a
// cascading faceted finder - nullable Category, Type, SKU and Barcode
// dropdowns that re-derive their options from each other's selections, so a
// combination can never cancel the others out into an empty list (filtered
// client-side so already-built sale lines survive). The picked product's
// price is shown as read-only text; every other attribute is just a way to
// locate it. The page UI lives in display/pos/sale.h.tt (state-driven HTML
// -> template, per the design rule in wiki/templates.md); this file keeps
// the data loader and the POST handler. The server then builds the whole
// order - staff/org from the session, customer NULL, status PAID, auto id +
// order number, delivery fee 0 - and computes every money figure from
// products.base_price_minor (+ variant price_delta_minor) x quantity in
// integer minor units (USD cents / KHR riels, per the product's
// base_currency; mixed-currency carts are rejected). A CASH payment is
// written and stock is decremented (quantity_milli), all in one
// transaction. The online / e-shop checkout path is untouched.
// =========================================================================

#define SALE_MAX_LINES 64
#define SALE_MAX_STOCK_ROWS 16

// Phase 1 fixed POS rate until 0010 seeds exchange_rates: 4,000.00 KHR
// per 1 USD -> fx_rate_x100 = KHR*100 per USD = 400000.
#define SALE_FX_USD_X100 400000LL

// Convert a minor-unit amount of `usd` currency into base KHR (riels):
// USD cents x fx/10000 (plan formula), KHR riels are already base.
static long long minor_to_khr(long long minor, bool usd) {
    return usd ? (minor * SALE_FX_USD_X100 + 5000) / 10000 : minor;
}

typedef struct { char id[40]; long long milli; } Stock_Row;

static void sv_copy(char *dst, size_t sz, String_View sv) {
    size_t n = sv.count < sz - 1 ? sv.count : sz - 1;
    if (n) memcpy(dst, sv.data, n);
    dst[n] = '\0';
}

// Emit a JSON string literal (with surrounding quotes). This JSON is
// embedded straight into a <script> block, so escape '"', '\', control
// bytes as \uXXXX, and also the characters <, > and & as the escapes
// <, > and & - that keeps a stray "</script>" or '&' inside a
// product name from ever breaking the page.
static void json_str(String_Builder *sb, const char *s) {
    sb_append_cstr(sb, "\"");
    if (s) {
        for (const unsigned char *p = (const unsigned char *) s; *p; ++p) {
            unsigned char c = *p;
            if (c == '"')       sb_append_cstr(sb, "\\\"");
            else if (c == '\\') sb_append_cstr(sb, "\\\\");
            else if (c == '<')  sb_append_cstr(sb, "\\u003c");
            else if (c == '>')  sb_append_cstr(sb, "\\u003e");
            else if (c == '&')  sb_append_cstr(sb, "\\u0026");
            else if (c == '\n') sb_append_cstr(sb, "\\n");
            else if (c == '\r') sb_append_cstr(sb, "\\r");
            else if (c == '\t') sb_append_cstr(sb, "\\t");
            else if (c < 0x20)  sb_appendf(sb, "\\u%04x", c);
            else                sb_append_buf(sb, (const char *) &c, 1);
        }
    }
    sb_append_cstr(sb, "\"");
}

// The sellable list as a JSON array the finder narrows client-side. One row
// per product variant, plus one for products with no variants. Each entry
// carries the product-level filter fields (category name, type label, product
// sku, barcode) next to the unit sku and effective price. `price` is in the
// currency's MAJOR units (USD cents /100, KHR riels as-is) so the page's
// fmt() keeps working; `cur` carries the currency. Dialect-neutral SQL.
static void sale_load_units(String_Builder *json) {
    db_t *db = open_webc_db();
    if (!db) return;
    static const char q[] =
        "SELECT p.id, v.id, p.name, COALESCE(v.variant_name, ''), "
               "COALESCE(v.sku, p.sku, ''), p.sku, COALESCE(p.barcode, ''), "
               "COALESCE(c.name, ''), "
               "COALESCE(d.label, p.product_type_dict_id, ''), "
               "p.base_currency, "
               "p.base_price_minor + COALESCE(v.price_delta_minor, 0) "
                   "AS price_minor "
        "FROM products p "
        "LEFT JOIN product_variants v ON v.product_id = p.id "
            "AND v.deleted_at IS NULL "
        "LEFT JOIN categories c ON c.id = p.category_id "
            "AND c.deleted_at IS NULL "
        "LEFT JOIN dictionaries d ON d.id = p.product_type_dict_id "
            "AND d.deleted_at IS NULL "
        "WHERE p.deleted_at IS NULL "
        "ORDER BY p.name;";
    sql_stmt st = {0};
    sb_append_cstr(json, "[");
    bool first = true;
    if (sql_prepare(db, q, &st)) {
        while (sql_step(&st) == SQL_ROW) {
            const char *pid   = sql_col_text(&st, 0);
            const char *vid   = sql_col_text(&st, 1);
            const char *name  = sql_col_text(&st, 2);
            const char *vname = sql_col_text(&st, 3);
            const char *usku  = sql_col_text(&st, 4);
            const char *psku  = sql_col_text(&st, 5);
            const char *bar   = sql_col_text(&st, 6);
            const char *cat   = sql_col_text(&st, 7);
            const char *type  = sql_col_text(&st, 8);
            const char *cur   = sql_col_text(&st, 9);
            const char *pmin  = sql_col_text(&st, 10);
            if (!pid || !pid[0]) continue;
            long long minor = pmin ? atoll(pmin) : 0;
            double major = (cur && cur[0] == 'U')
                ? (double) minor / 100.0 : (double) minor;
            const char *key = (vid && vid[0])
                ? temp_sprintf("%s:%s", pid, vid) : pid;
            String_Builder disp = {0};
            sb_append_cstr(&disp, name ? name : "");
            if (vname && vname[0]) {
                sb_append_cstr(&disp, " \xE2\x80\xA2 ");
                sb_append_cstr(&disp, vname);
            }
            sb_append_null(&disp);
            if (!first) sb_append_cstr(json, ",");
            first = false;
            sb_append_cstr(json, "{\"key\":");
            json_str(json, key);
            sb_append_cstr(json, ",\"name\":");
            json_str(json, disp.items ? disp.items : "");
            sb_append_cstr(json, ",\"sku\":");
            json_str(json, usku);
            sb_append_cstr(json, ",\"psku\":");
            json_str(json, psku);
            sb_append_cstr(json, ",\"barcode\":");
            json_str(json, bar);
            sb_append_cstr(json, ",\"cat\":");
            json_str(json, cat);
            sb_append_cstr(json, ",\"type\":");
            json_str(json, type);
            sb_append_cstr(json, ",\"cur\":");
            json_str(json, cur);
            sb_appendf(json, ",\"price\":%.2f}", major);
            sb_free(disp);
        }
    }
    sql_finalize(&st);
    sb_append_cstr(json, "]");
    db_close(db);
}

// The page UI is display/pos/sale.h.tt (design rule: state-driven HTML
// lives in a .tt template). This host feeds it three islands: the error
// banner text, the staff gate and the sellable-unit JSON payload.
static void render_sale(Serve_Context *sc, bool can_sell, const char *err) {
    String_Builder units = {0};
    sale_load_units(&units);
    sb_append_null(&units);

    String_Builder *sb = &sc->body;
    sb->count = 0;
    render_page_header(sb, "New sale", "/pos/sale");
#include "build/h_to_html/pos/sale.h"
    render_page_footer(sb);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
    sb_free(units);
}

void serve_pos_sale(Serve_Context *sc) {
    const Auth_User *au = auth_current_user();
    bool can = au && au->staff_id && au->staff_id[0]
               && au->org_unit_id && au->org_unit_id[0];
    render_sale(sc, can, NULL);
}

void serve_pos_sale_post(Serve_Context *sc) {
    const Auth_User *au = auth_current_user();
    bool can = au && au->staff_id && au->staff_id[0]
               && au->org_unit_id && au->org_unit_id[0];
    if (!can) {
        render_sale(sc, false, "This account can't record a sale.");
        return;
    }

    String_View req  = sb_to_sv(sc->request);
    String_View body = sb_to_sv(sc->body);

    // Posted lines: line{i}_item ("pid" or "pid:vid") + line{i}_qty. A line
    // removed in the UI leaves a gap, so scan every index and keep the
    // non-empty ones instead of stopping at the first hole. Quantity is
    // posted as whole units and stored as milli-units (1000 = 1.000).
    typedef struct { char pid[40], vid[40]; long long qty_milli; } Posted;
    Posted posted[SALE_MAX_LINES];
    size_t n = 0;
    for (int i = 0; i < SALE_MAX_LINES; ++i) {
        char ki[24], kq[24];
        snprintf(ki, sizeof ki, "line%d_item", i);
        snprintf(kq, sizeof kq, "line%d_qty", i);
        String_View item = form_text(req, body, ki);
        if (item.count == 0) continue;
        char pid[40] = {0}, vid[40] = {0};
        const char *colon = (const char *) memchr(item.data, ':', item.count);
        if (colon) {
            size_t plen = (size_t) (colon - item.data);
            memcpy(pid, item.data, plen < 39 ? plen : 39);
            sv_copy(vid, sizeof vid, (String_View) {
                .data = colon + 1, .count = item.count - plen - 1 });
        } else {
            sv_copy(pid, sizeof pid, item);
        }
        if (!pid[0]) continue;
        long long qty_milli = 1000;
        String_View qv = form_text(req, body, kq);
        if (qv.count) {
            char b[32]; sv_copy(b, sizeof b, qv);
            double q = atof(b);
            if (q > 0) qty_milli = (long long) (q * 1000.0 + 0.5);
        }
        if (qty_milli < 1000) qty_milli = 1000;
        if (n < SALE_MAX_LINES) {
            memcpy(posted[n].pid, pid, sizeof pid);
            memcpy(posted[n].vid, vid, sizeof vid);
            posted[n].qty_milli = qty_milli;
            ++n;
        }
    }
    if (n == 0) {
        render_sale(sc, true, "Add at least one product.");
        return;
    }

    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }
    if (!sql_txn_begin(db)) { db_close(db); serve_error(sc, 500); return; }

    const char *fail = NULL;

    // Resolve each line's unit price + cost from the DB (never trust the
    // form). unit_price_minor = base_price_minor + variant price_delta_minor;
    // unit_cost_minor = products.cost_price_minor. The whole cart must share
    // one currency (orders carry a single currency_code + fx_rate_x100).
    typedef struct {
        char pid[40], vid[40], cur[8];
        long long qty_milli, unit_price_minor, unit_cost_minor, line_minor;
    } Res;
    Res res[SALE_MAX_LINES];
    long long subtotal = 0;
    bool usd = false;
    bool cur_set = false;
    static const char price_sql[] =
        "SELECT p.base_price_minor, p.cost_price_minor, p.base_currency, "
               "COALESCE(v.price_delta_minor, 0) "
        "FROM products p "
        "LEFT JOIN product_variants v ON v.id = ? AND v.product_id = p.id "
        "WHERE p.id = ? AND p.deleted_at IS NULL;";
    static const char price_pg[] =
        "SELECT p.base_price_minor, p.cost_price_minor, p.base_currency, "
               "COALESCE(v.price_delta_minor, 0) "
        "FROM products p "
        "LEFT JOIN product_variants v ON v.id = $1 AND v.product_id = p.id "
        "WHERE p.id = $2 AND p.deleted_at IS NULL;";
    static const char *const price_q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = price_sql,
        [SQL_MYSQL]    = price_sql,
        [SQL_POSTGRES] = price_pg,
    };
    for (size_t i = 0; i < n && !fail; ++i) {
        sql_stmt st = {0};
        long long base = 0, cost = 0, delta = 0;
        const char *cur = NULL;
        bool got = false;
        if (sql_prepare(db, price_q[db->lang], &st)
            && sql_bind(&st, 1, sql_fgsv(sv_from_cstr(posted[i].vid)))
            && sql_bind(&st, 2, SQL_SV(sv_from_cstr(posted[i].pid)))
            && sql_step(&st) == SQL_ROW) {
            const char *b = sql_col_text(&st, 0);
            const char *c = sql_col_text(&st, 1);
            cur = sql_col_text(&st, 2);
            const char *d = sql_col_text(&st, 3);
            base  = b ? atoll(b) : 0;
            cost  = c ? atoll(c) : 0;
            delta = d ? atoll(d) : 0;
            got = true;
        }
        sql_finalize(&st);
        if (!got) { fail = "Unknown product in the sale."; break; }
        if (!cur_set) {
            snprintf(res[i].cur, sizeof res[i].cur, "%s",
                     (cur && cur[0]) ? cur : "KHR");
            usd = res[i].cur[0] == 'U';
            cur_set = true;
        } else if (!cur || strcmp(cur, res[0].cur) != 0) {
            fail = "One sale cannot mix KHR and USD products.";
            break;
        } else {
            snprintf(res[i].cur, sizeof res[i].cur, "%s", res[0].cur);
        }
        memcpy(res[i].pid, posted[i].pid, sizeof res[i].pid);
        memcpy(res[i].vid, posted[i].vid, sizeof res[i].vid);
        res[i].qty_milli        = posted[i].qty_milli;
        res[i].unit_price_minor = base + delta;
        res[i].unit_cost_minor  = cost;
        res[i].line_minor = (res[i].unit_price_minor * res[i].qty_milli + 500)
                            / 1000;
        subtotal += res[i].line_minor;
    }
    const long long fx_x100 = usd ? SALE_FX_USD_X100 : 100;

    // Order row: session staff + org, customer NULL, PAID, delivery 0.
    char order_id[40] = {0}, order_number[40] = {0};
    if (!fail && !webc_uuid(order_id)) fail = "Could not allocate an order id.";
    if (!fail) {
        char tail[40];
        webc_uuid(tail);
        {
            char *s = tail, *d = tail;
            while (*s) {
                if (*s != '-') *d++ = *s;
                ++s;
            }
            *d = 0;
        }
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        snprintf(order_number, sizeof order_number, "POS-%02d%02d%02d-%.8s",
                 (tmv.tm_year + 1900) % 100, tmv.tm_mon + 1, tmv.tm_mday, tail);
    }
    if (!fail) {
        const char *sub  = temp_sprintf("%lld", subtotal);
        const char *fxs  = temp_sprintf("%lld", fx_x100);
        const char *base = temp_sprintf("%lld", minor_to_khr(subtotal, usd));
        static const char oq_q[] =
            "INSERT INTO orders (id, org_unit_id, staff_id, customer_id, "
            "order_number, order_status_dict_id, currency_code, "
            "fx_rate_x100, subtotal_minor, discount_minor, tax_minor, "
            "delivery_fee_minor, total_amount_minor, base_total_khr) "
            "VALUES (?, ?, ?, NULL, ?, 'PAID', ?, ?, ?, 0, 0, 0, ?, ?);";
        static const char oq_pg[] =
            "INSERT INTO orders (id, org_unit_id, staff_id, customer_id, "
            "order_number, order_status_dict_id, currency_code, "
            "fx_rate_x100, subtotal_minor, discount_minor, tax_minor, "
            "delivery_fee_minor, total_amount_minor, base_total_khr) "
            "VALUES ($1, $2, $3, NULL, $4, 'PAID', $5, $6, $7, 0, 0, 0, "
            "$8, $9);";
        static const char *const oq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = oq_q, [SQL_MYSQL] = oq_q, [SQL_POSTGRES] = oq_pg,
        };
        sql_stmt st = {0};
        if (sql_prepare(db, oq[db->lang], &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(order_id)))
            && sql_bind(&st, 2, SQL_SV(sv_from_cstr(au->org_unit_id)))
            && sql_bind(&st, 3, SQL_SV(sv_from_cstr(au->staff_id)))
            && sql_bind(&st, 4, SQL_SV(sv_from_cstr(order_number)))
            && sql_bind(&st, 5, SQL_SV(sv_from_cstr(res[0].cur)))
            && sql_bind(&st, 6, SQL_SV(sv_from_cstr(fxs)))
            && sql_bind(&st, 7, SQL_SV(sv_from_cstr(sub)))
            && sql_bind(&st, 8, SQL_SV(sv_from_cstr(sub)))
            && sql_bind(&st, 9, SQL_SV(sv_from_cstr(base)))
            && sql_final_step(&st)) {
            // stored
        } else {
            fail = "Could not save the order.";
        }
        sql_finalize(&st);
    }

    // Lines + stock movement + payment.
    if (!fail) {
        static const char item_sql[] =
            "INSERT INTO order_items (order_id, product_id, variant_id, "
            "unit_price_minor, qty_milli, discount_minor, tax_minor, "
            "total_line_minor, cogs_khr) VALUES (?, ?, ?, ?, ?, 0, 0, ?, ?);";
        static const char item_pg[] =
            "INSERT INTO order_items (order_id, product_id, variant_id, "
            "unit_price_minor, qty_milli, discount_minor, tax_minor, "
            "total_line_minor, cogs_khr) "
            "VALUES ($1, $2, $3, $4, $5, 0, 0, $6, $7);";
        static const char *const iq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = item_sql, [SQL_MYSQL] = item_sql,
            [SQL_POSTGRES] = item_pg,
        };
        // Stock is pooled per product (variant rows included), preferring
        // this org's rows - mirrors the e-shop checkout. Quantities are
        // milli-units (1000 = 1.000 unit).
        static const char stock_sql[] =
            "SELECT id, quantity_milli FROM inventory_stocks "
            "WHERE product_id = ? AND deleted_at IS NULL "
            "ORDER BY CASE WHEN org_unit_id = ? THEN 0 ELSE 1 END, id;";
        static const char stock_pg[] =
            "SELECT id, quantity_milli FROM inventory_stocks "
            "WHERE product_id = $1 AND deleted_at IS NULL "
            "ORDER BY CASE WHEN org_unit_id = $2 THEN 0 ELSE 1 END, id;";
        static const char *const stock_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = stock_sql, [SQL_MYSQL] = stock_sql,
            [SQL_POSTGRES] = stock_pg,
        };
        static const char dec_sql[] =
            "UPDATE inventory_stocks SET quantity_milli = quantity_milli - ? "
            "WHERE id = ?;";
        static const char dec_pg[] =
            "UPDATE inventory_stocks SET quantity_milli = quantity_milli - $1 "
            "WHERE id = $2;";
        static const char *const dec_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = dec_sql, [SQL_MYSQL] = dec_sql,
            [SQL_POSTGRES] = dec_pg,
        };
        static const char led_sql[] =
            "INSERT INTO stock_ledger (stock_id, reference_type, "
            "reference_id, qty_change_milli, balance_after_milli, "
            "unit_cost_khr, total_cost_khr, created_by, note) "
            "VALUES (?, 'ORDER', ?, ?, ?, ?, ?, ?, ?);";
        static const char led_pg[] =
            "INSERT INTO stock_ledger (stock_id, reference_type, "
            "reference_id, qty_change_milli, balance_after_milli, "
            "unit_cost_khr, total_cost_khr, created_by, note) "
            "VALUES ($1, 'ORDER', $2, $3, $4, $5, $6, $7, $8);";
        static const char *const led_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = led_sql, [SQL_MYSQL] = led_sql,
            [SQL_POSTGRES] = led_pg,
        };
        for (size_t i = 0; i < n && !fail; ++i) {
            const char *unit = temp_sprintf("%lld", res[i].unit_price_minor);
            const char *qty  = temp_sprintf("%lld", res[i].qty_milli);
            const char *line = temp_sprintf("%lld", res[i].line_minor);
            const char *cogs = temp_sprintf(
                "%lld", minor_to_khr(
                    (res[i].unit_cost_minor * res[i].qty_milli + 500) / 1000,
                    usd));
            sql_stmt st = {0};
            if (sql_prepare(db, iq[db->lang], &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(order_id)))
                && sql_bind(&st, 2, SQL_SV(sv_from_cstr(res[i].pid)))
                && sql_bind(&st, 3, sql_fgsv(sv_from_cstr(res[i].vid)))
                && sql_bind(&st, 4, SQL_SV(sv_from_cstr(unit)))
                && sql_bind(&st, 5, SQL_SV(sv_from_cstr(qty)))
                && sql_bind(&st, 6, SQL_SV(sv_from_cstr(line)))
                && sql_bind(&st, 7, SQL_SV(sv_from_cstr(cogs)))
                && sql_final_step(&st)) {
                // stored
            } else {
                fail = "Could not save a sale line.";
            }
            sql_finalize(&st);
            if (fail) break;

            // Stock movement (skip products with no tracked stock rows).
            Stock_Row rows[SALE_MAX_STOCK_ROWS];
            size_t nr = 0;
            long long avail = 0;
            st = (sql_stmt) {0};
            if (sql_prepare(db, stock_q[db->lang], &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(res[i].pid)))
                && sql_bind(&st, 2, SQL_SV(sv_from_cstr(au->org_unit_id)))) {
                while (sql_step(&st) == SQL_ROW && nr < SALE_MAX_STOCK_ROWS) {
                    const char *sid = sql_col_text(&st, 0);
                    const char *sq  = sql_col_text(&st, 1);
                    if (!sid) continue;
                    snprintf(rows[nr].id, sizeof rows[nr].id, "%s", sid);
                    rows[nr].milli = sq ? atoll(sq) : 0;
                    avail += rows[nr].milli;
                    ++nr;
                }
            }
            sql_finalize(&st);
            if (avail < res[i].qty_milli) {
                fail = "Not enough stock for a sale line.";
                break;
            }
            long long need = res[i].qty_milli;
            long long unit_cost_khr =
                minor_to_khr(res[i].unit_cost_minor, usd);
            for (size_t r = 0; r < nr && need > 0; ++r) {
                long long take = rows[r].milli < need ? rows[r].milli : need;
                if (take <= 0) continue;
                long long bal = rows[r].milli - take;
                const char *take_s = temp_sprintf("%lld", take);
                const char *chg_s  = temp_sprintf("%lld", -take);
                const char *bal_s  = temp_sprintf("%lld", bal);
                const char *tco_s  = temp_sprintf(
                    "%lld", -((unit_cost_khr * take + 500) / 1000));
                const char *uc_s   = temp_sprintf("%lld", unit_cost_khr);
                const char *note   = temp_sprintf("POS %s", order_number);
                st = (sql_stmt) {0};
                if (sql_prepare(db, dec_q[db->lang], &st)
                    && sql_bind(&st, 1, SQL_SV(sv_from_cstr(take_s)))
                    && sql_bind(&st, 2, SQL_SV(sv_from_cstr(rows[r].id)))
                    && sql_final_step(&st)) {
                    // decremented
                } else {
                    fail = "Could not adjust stock.";
                }
                sql_finalize(&st);
                if (fail) break;
                st = (sql_stmt) {0};
                if (sql_prepare(db, led_q[db->lang], &st)
                    && sql_bind(&st, 1, SQL_SV(sv_from_cstr(rows[r].id)))
                    && sql_bind(&st, 2, SQL_SV(sv_from_cstr(order_id)))
                    && sql_bind(&st, 3, SQL_SV(sv_from_cstr(chg_s)))
                    && sql_bind(&st, 4, SQL_SV(sv_from_cstr(bal_s)))
                    && sql_bind(&st, 5, SQL_SV(sv_from_cstr(uc_s)))
                    && sql_bind(&st, 6, SQL_SV(sv_from_cstr(tco_s)))
                    && sql_bind(&st, 7, SQL_SV(sv_from_cstr(au->id)))
                    && sql_bind(&st, 8, SQL_SV(sv_from_cstr(note)))
                    && sql_final_step(&st)) {
                    // ledger row
                } else {
                    fail = "Could not record the stock ledger.";
                }
                sql_finalize(&st);
                need -= take;
            }
        }
    }

    // Cash payment for the total (so sales reports + finance see it).
    if (!fail) {
        const char *tot = temp_sprintf("%lld", subtotal);
        const char *fxs = temp_sprintf("%lld", fx_x100);
        const char *bkh = temp_sprintf("%lld", minor_to_khr(subtotal, usd));
        static const char pay_sql[] =
            "INSERT INTO payments (order_id, shift_id, "
            "received_by_staff_id, payment_method_dict_id, payment_type, "
            "currency_code, fx_rate_x100, tendered_minor, change_minor, "
            "change_currency, applied_minor, base_amount_khr, "
            "payment_status) "
            "VALUES (?, NULL, ?, 'CASH', 'PAYMENT', ?, ?, ?, 0, ?, ?, ?, "
            "'COMPLETED');";
        static const char pay_pg[] =
            "INSERT INTO payments (order_id, shift_id, "
            "received_by_staff_id, payment_method_dict_id, payment_type, "
            "currency_code, fx_rate_x100, tendered_minor, change_minor, "
            "change_currency, applied_minor, base_amount_khr, "
            "payment_status) "
            "VALUES ($1, NULL, $2, 'CASH', 'PAYMENT', $3, $4, $5, 0, $6, "
            "$7, $8, 'COMPLETED');";
        static const char *const pq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = pay_sql, [SQL_MYSQL] = pay_sql,
            [SQL_POSTGRES] = pay_pg,
        };
        sql_stmt st = {0};
        if (sql_prepare(db, pq[db->lang], &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(order_id)))
            && sql_bind(&st, 2, SQL_SV(sv_from_cstr(au->staff_id)))
            && sql_bind(&st, 3, SQL_SV(sv_from_cstr(res[0].cur)))
            && sql_bind(&st, 4, SQL_SV(sv_from_cstr(fxs)))
            && sql_bind(&st, 5, SQL_SV(sv_from_cstr(tot)))
            && sql_bind(&st, 6, SQL_SV(sv_from_cstr(res[0].cur)))
            && sql_bind(&st, 7, SQL_SV(sv_from_cstr(tot)))
            && sql_bind(&st, 8, SQL_SV(sv_from_cstr(bkh)))
            && sql_final_step(&st)) {
            // paid
        } else {
            fail = "Could not record the payment.";
        }
        sql_finalize(&st);
    }

    // System blame: the whole till transaction is one composite admin write.
    // Audit inside the txn so a failed audit row rolls the sale back.
    if (!fail) {
        const char *newv = temp_sprintf(
            "{\"order_number\":\"%s\",\"total_minor\":%lld}",
            order_number, subtotal);
        if (!audit_log(db, sc, "orders", order_id, "INSERT", NULL, newv, NULL)) {
            fail = "Could not write the audit row.";
        }
    }
    if (!fail) {
        const char *newv = temp_sprintf(
            "{\"order_id\":\"%s\",\"applied_minor\":%lld}",
            order_id, subtotal);
        if (!audit_log(db, sc, "payments", order_id, "INSERT", NULL, newv, NULL)) {
            fail = "Could not write the audit row.";
        }
    }

    if (fail) sql_txn_rollback(db);
    else      sql_txn_commit(db);
    db_close(db);

    if (fail) { render_sale(sc, true, fail); return; }
    http_render_redirect(sc, 303, "/pos/orders");
}
