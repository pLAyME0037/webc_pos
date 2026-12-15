#include "shop.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "src/platform/platform.h"

#include "src/http/utils.h"
#include "src/i18n/i18n.h"
#include "src/db/db.h"
#include "src/shop/activity.h"
#include "src/pos/fifo.h"
#include "src/pos/journal.h"
#include "src/core/audit.h"

#include "third_party/nob/nob.h"

// Guest checkout - the ONLY customer-facing order path (Phase 11):
//   * every price/total is computed from the DB cart, posted amounts are
//     ignored;
//   * stock is decremented + written to stock_ledger inside one transaction
//     together with order/items/delivery, all-or-nothing;
//   * order.org/staff are the deterministic first rows (schema: NOT NULL),
//     status starts PENDING, no payment row - staff complete it in /pos.
// The admin form at /pos/orders/create stays for staff behind auth_gate().

#define CHECKOUT_MAX_STOCK_ROWS 16

static bool sv_nonempty(String_View s) {
    for (size_t i = 0; i < s.count; ++i) {
        char c = s.data[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return true;
    }
    return false;
}

static const char *sv_cstr(String_View s) {
    return temp_sprintf("%.*s", (int) s.count, s.data);
}

// Order status label: tr("status.<code>") with the raw dictionary id as
// the last fallback (unknown codes pass through untranslated).
static const char *status_label(const char *code) {
    if (!code || !code[0]) return "";
    const char *t = tr(temp_sprintf("status.%s", code), "");
    return t[0] ? t : code;
}

// ---------------------------------------------------------------------------
// Checkout page (GET + error re-renders from POST)
// ---------------------------------------------------------------------------

static void render_checkout(Serve_Context *sc, const Shop_Cart *cart,
                            String_View name, String_View phone,
                            String_View addr, String_View note,
                            const char *err)
{
    String_Builder content = {0};
    shop_chrome_start(&content, sc, "/checkout");

    // Summary + form: display/shop/checkout.h.tt (design rule: state-driven
    // HTML belongs to a template).
String_Builder *sb = &content;
#include "build/h_to_html/shop/checkout.h"

    shop_chrome_end(&content);
    shop_render(sc, 200, tr("checkout.page_title", "ការបង់ប្រាក់"), &content);
    sb_free(content);
}

void serve_shop_checkout(Serve_Context *sc) {
    Shop_Cart cart = {0};
    shop_cart_load(sc, &cart);
    size_t live = 0;
    for (size_t i = 0; i < cart.count; ++i) live += cart.items[i].valid ? 1 : 0;
    if (live == 0) {
        http_render_redirect(sc, 303, "/cart");
        return;
    }
    String_View none = {0};
    render_checkout(sc, &cart, none, none, none, none, NULL);
}

// ---------------------------------------------------------------------------
// POST /checkout - create the order
// ---------------------------------------------------------------------------

typedef struct {
    char   id[40];
    long long milli;
} Stock_Row;

// The cart's currency: every line must share it (orders carry a single
// currency_code + fx_rate_x100). Returns "" when the cart mixes currencies.
static const char *cart_currency(const Shop_Cart *cart) {
    const char *cur = NULL;
    for (size_t i = 0; i < cart->count; ++i) {
        const Shop_Cart_Item *it = &cart->items[i];
        if (!it->valid) continue;
        if (!cur) cur = it->cur;
        else if (strcmp(cur, it->cur) != 0) return "";
    }
    return cur ? cur : "KHR";
}

// Phase 1 fixed POS rate until 0010 seeds exchange_rates: 4,000.00 KHR
// per 1 USD -> fx_rate_x100 = KHR*100 per USD = 400000. Base amounts
// (base_total_khr, cogs_khr) are KHR riels; USD minor units are cents
// (minor x fx/10000 = cents x 40).
#define CHECKOUT_FX_USD_X100 400000LL

static long long checkout_minor_to_khr(long long minor, bool usd) {
    return usd ? (minor * CHECKOUT_FX_USD_X100 + 5000) / 10000 : minor;
}

void serve_shop_checkout_post(Serve_Context *sc) {
    String_View req  = sb_to_sv(sc->request);
    String_View body = sb_to_sv(sc->body);
    String_View name = form_text(req, body, "name");
    String_View phone = form_text(req, body, "phone");
    String_View addr = form_text(req, body, "address");
    String_View note = form_text(req, body, "note");

    Shop_Cart cart = {0};
    shop_cart_load(sc, &cart);
    size_t live = 0;
    for (size_t i = 0; i < cart.count; ++i) live += cart.items[i].valid ? 1 : 0;
    if (live == 0) {
        http_render_redirect(sc, 303, "/cart");
        return;
    }
    if (!sv_nonempty(name)) {
        render_checkout(sc, &cart, name, phone, addr, note,
                        tr("checkout.err_name", "សូមបំពេញឈ្មោះ"));
        return;
    }
    if (!sv_nonempty(phone) || phone.count < 6) {
        render_checkout(sc, &cart, name, phone, addr, note,
                        tr("checkout.err_phone",
                           "សូមបញ្ចូលលេខទូរស័ព្ទត្រឹមត្រូវ"));
        return;
    }
    if (!sv_nonempty(addr)) {
        render_checkout(sc, &cart, name, phone, addr, note,
                        tr("checkout.err_address", "សូមបំពេញអាសយដ្ឋាន"));
        return;
    }

    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }
    if (!sql_txn_begin(db)) { db_close(db); serve_error(sc, 500); return; }

    const char *fail = NULL;
    char order_id[40] = {0};
    const char *order_number = NULL;
    long long cogs_total = 0; // KHR, summed over the posted lines
    long long subtotal = cart.subtotal_minor;
    const char *currency = cart_currency(&cart);
    if (!currency[0]) {
        fail = tr("checkout.err_currency",
                  "មិនអាចកាន់រូបិយប័ណ្ណចម្រុះក្នុងការបញ្ជាទិញតែមួយបានទេ");
        currency = "KHR";
    }
    const bool usd = currency[0] == 'U';
    const long long fx_x100 = usd ? CHECKOUT_FX_USD_X100 : 100;
    const long long base_total_khr =
        checkout_minor_to_khr(subtotal, usd);

    // Deterministic org/staff (orders.* are NOT NULL; seeds guarantee both).
    char org_id[40] = {0}, staff_id[40] = {0};
    {
        static const char *const org_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT id FROM org_units "
                             "WHERE deleted_at IS NULL ORDER BY id LIMIT 1;",
            [SQL_MYSQL]    = "SELECT id FROM org_units "
                             "WHERE deleted_at IS NULL ORDER BY id LIMIT 1;",
            [SQL_POSTGRES] = "SELECT id FROM org_units "
                             "WHERE deleted_at IS NULL ORDER BY id LIMIT 1;",
        };
        sql_stmt stmt = {0};
        if (sql_prepare(db, org_q[db->lang], &stmt)
            && sql_step(&stmt) == SQL_ROW) {
            const char *v = sql_col_text(&stmt, 0);
            if (v) snprintf(org_id, sizeof(org_id), "%s", v);
        }
        sql_finalize(&stmt);
        stmt = (sql_stmt) {0};
        if (sql_prepare(db,
                "SELECT id FROM staff WHERE deleted_at IS NULL "
                "ORDER BY id LIMIT 1;", &stmt)
            && sql_step(&stmt) == SQL_ROW) {
            const char *v = sql_col_text(&stmt, 0);
            if (v) snprintf(staff_id, sizeof(staff_id), "%s", v);
        }
        sql_finalize(&stmt);
    }
    if (!org_id[0] || !staff_id[0]) {
        fail = tr("checkout.err_org", "មិនអាចកំណត់ហាងបានទេ");
    }

    // stock_ledger.created_by is a users(id) FK - the actor is a user,
    // never the staff row picked above (different id space).
    char actor_id[40] = {0};
    {
        sql_stmt stmt = {0};
        if (sql_prepare(db,
                "SELECT id FROM users ORDER BY id LIMIT 1;", &stmt)
            && sql_step(&stmt) == SQL_ROW) {
            const char *v = sql_col_text(&stmt, 0);
            if (v) snprintf(actor_id, sizeof(actor_id), "%s", v);
        }
        sql_finalize(&stmt);
    }
    if (!actor_id[0]) {
        fail = tr("checkout.err_org", "មិនអាចកំណត់ហាងបានទេ");
    }

    // Customer: reuse by phone, else create customers (+ users) rows.
    char customer_id[40] = {0};
    if (!fail) {
        static const char *const find_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT id, COALESCE(customer_id, ''), "
                             "user_type_dict_id FROM users "
                             "WHERE phone = ? AND deleted_at IS NULL "
                             "LIMIT 1;",
            [SQL_MYSQL]    = "SELECT id, COALESCE(customer_id, ''), "
                             "user_type_dict_id FROM users "
                             "WHERE phone = ? AND deleted_at IS NULL "
                             "LIMIT 1;",
            [SQL_POSTGRES] = "SELECT id, COALESCE(customer_id, ''), "
                             "user_type_dict_id FROM users "
                             "WHERE phone = $1 AND deleted_at IS NULL "
                             "LIMIT 1;",
        };
        char found_uid[40] = {0}, found_cid[40] = {0};
        char found_type[40] = {0};
        {
            sql_stmt stmt = {0};
            if (sql_prepare(db, find_q[db->lang], &stmt)
                && sql_bind(&stmt, 1, SQL_SV(phone))
                && sql_step(&stmt) == SQL_ROW) {
                const char *u = sql_col_text(&stmt, 0);
                const char *c = sql_col_text(&stmt, 1);
                const char *t = sql_col_text(&stmt, 2);
                if (u) snprintf(found_uid, sizeof(found_uid), "%s", u);
                if (c) snprintf(found_cid, sizeof(found_cid), "%s", c);
                if (t) snprintf(found_type, sizeof(found_type), "%s", t);
            }
            sql_finalize(&stmt);
        }

        if (found_cid[0]) {
            snprintf(customer_id, sizeof(customer_id), "%s", found_cid);
        } else {
            // New customers row (defaults: TIER_1, 0 points).
            static const char *const ins_q[SQL_LANG_COUNT] = {
                [SQL_SQLITE]   = "INSERT INTO customers (id) VALUES (?);",
                [SQL_MYSQL]    = "INSERT INTO customers (id) VALUES (?);",
                [SQL_POSTGRES] = "INSERT INTO customers (id) VALUES ($1);",
            };
            char cid[40];
            webc_uuid(cid);
            sql_stmt stmt = {0};
            if (sql_prepare(db, ins_q[db->lang], &stmt)
                && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(cid)))
                && sql_final_step(&stmt)) {
                snprintf(customer_id, sizeof(customer_id), "%s", cid);
            }
            sql_finalize(&stmt);
            if (!customer_id[0]) {
                fail = tr("checkout.err_customer",
                          "មិនអាចបង្កើតគណនីអតិថិជនបានទេ");
            } else if (found_uid[0]
                       && strcmp(found_type, "CUSTOMER") == 0) {
                // Existing customer-type user without a link: attach it so
                // reports resolve the name through users.customer_id.
                static const char *const link_q[SQL_LANG_COUNT] = {
                    [SQL_SQLITE]   = "UPDATE users SET customer_id = ? "
                                     "WHERE id = ?;",
                    [SQL_MYSQL]    = "UPDATE users SET customer_id = ? "
                                     "WHERE id = ?;",
                    [SQL_POSTGRES] = "UPDATE users SET customer_id = $1 "
                                     "WHERE id = $2;",
                };
                sql_stmt stmt = {0};
                if (sql_prepare(db, link_q[db->lang], &stmt)
                    && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(customer_id)))
                    && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(found_uid)))
                    && sql_final_step(&stmt)) {
                    // linked
                } else {
                    fail = tr("checkout.err_link",
                              "មិនអាចភ្ជាប់គណនីអតិថិជនបានទេ");
                }
                sql_finalize(&stmt);
            } else if (!found_uid[0]) {
                // Fresh guest: users row so /pos/users shows the buyer.
                // username derives from the unique phone (email stays NULL
                // - 0007: only filled when the buyer deliberately creates
                // an account); the empty hash keeps the account out of any
                // login (login also requires ADMIN).
                // One checkout "name" box -> 0003 first_name/last_name:
                // split at the first space, rest stays in last_name.
                String_View g_first = name, g_last = sv_from_cstr("");
                for (size_t i = 0; i < name.count; ++i) {
                    if (name.data[i] == ' ') {
                        g_first.count = i;
                        g_last.data = name.data + i + 1;
                        g_last.count = name.count - i - 1;
                        break;
                    }
                }
                static const char *const uq[SQL_LANG_COUNT] = {
                    [SQL_SQLITE] = "INSERT INTO users "
                        "(id, first_name, last_name, username, email, phone, "
                         "password_hash, user_type_dict_id, customer_id) "
                        "VALUES (?, ?, ?, ?, ?, ?, '', 'CUSTOMER', ?);",
                    [SQL_MYSQL] = "INSERT INTO users "
                        "(id, first_name, last_name, username, email, phone, "
                         "password_hash, user_type_dict_id, customer_id) "
                        "VALUES (?, ?, ?, ?, ?, ?, '', 'CUSTOMER', ?);",
                    [SQL_POSTGRES] = "INSERT INTO users "
                        "(id, first_name, last_name, username, email, phone, "
                         "password_hash, user_type_dict_id, customer_id) "
                        "VALUES ($1, $2, $3, $4, $5, $6, '', 'CUSTOMER', $7);",
                };
                char uid[40];
                webc_uuid(uid);
                const char *ph = sv_cstr(phone);
                sql_stmt stmt = {0};
                if (sql_prepare(db, uq[db->lang], &stmt)
                    && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(uid)))
                    && sql_bind(&stmt, 2, SQL_SV(g_first))
                    && sql_bind(&stmt, 3, SQL_SV(g_last))
                    && sql_bind(&stmt, 4, SQL_SV(sv_from_cstr(ph)))
                    && sql_bind(&stmt, 5, SQL_NIL())   // email: NULL (optional)
                    && sql_bind(&stmt, 6, SQL_SV(phone))
                    && sql_bind(&stmt, 7, SQL_SV(sv_from_cstr(customer_id)))
                    && sql_final_step(&stmt)) {
                    // created
                } else {
                    fail = tr("checkout.err_customer",
                              "មិនអាចបង្កើតគណនីអតិថិជនបានទេ");
                }
                sql_finalize(&stmt);
            }
            // else: phone belongs to a non-CUSTOMER user (staff) - keep the
            // order customer separate, contact travels in the delivery row.
        }
    }

    // Order row.
    if (!fail) {
        webc_uuid(order_id);
        char onum[40], uuid_tail[40];
        time_t now = time(NULL);
        struct tm tmv;
        // WEB-YYMMDD is the shop's day, not UTC's: between 00:00 and 07:00
        // local (+07) the UTC date is still yesterday.
        localtime_r(&now, &tmv);
        webc_uuid(uuid_tail);
        // Strip dashes: "WEB-YYMMDD-" + first 8 hex chars = 19 chars.
        {
            char *src = uuid_tail, *dst = uuid_tail;
            while (*src) { if (*src != '-') *dst++ = *src; ++src; }
            *dst = '\0';
        }
        snprintf(onum, sizeof(onum), "WEB-%02d%02d%02d-%.8s",
                 (tmv.tm_year + 1900) % 100, tmv.tm_mon + 1, tmv.tm_mday,
                 uuid_tail);
        order_number = temp_strdup(onum);

        static const char *const oq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = "INSERT INTO orders "
                "(id, org_unit_id, staff_id, customer_id, order_number, "
                 "order_status_dict_id, currency_code, fx_rate_x100, "
                 "subtotal_minor, discount_minor, tax_minor, "
                 "delivery_fee_minor, total_amount_minor, base_total_khr) "
                "VALUES (?, ?, ?, ?, ?, 'PENDING', ?, ?, ?, 0, 0, 0, ?, ?);",
            [SQL_MYSQL] = "INSERT INTO orders "
                "(id, org_unit_id, staff_id, customer_id, order_number, "
                 "order_status_dict_id, currency_code, fx_rate_x100, "
                 "subtotal_minor, discount_minor, tax_minor, "
                 "delivery_fee_minor, total_amount_minor, base_total_khr) "
                "VALUES (?, ?, ?, ?, ?, 'PENDING', ?, ?, ?, 0, 0, 0, ?, ?);",
            [SQL_POSTGRES] = "INSERT INTO orders "
                "(id, org_unit_id, staff_id, customer_id, order_number, "
                 "order_status_dict_id, currency_code, fx_rate_x100, "
                 "subtotal_minor, discount_minor, tax_minor, "
                 "delivery_fee_minor, total_amount_minor, base_total_khr) "
                "VALUES ($1, $2, $3, $4, $5, 'PENDING', $6, $7, $8, 0, 0, "
                 "0, $9, $10);",
        };
        const char *sub = temp_sprintf("%lld", subtotal);
        const char *fxs = temp_sprintf("%lld", fx_x100);
        const char *bkh = temp_sprintf("%lld", base_total_khr);
        sql_stmt stmt = {0};
        if (sql_prepare(db, oq[db->lang], &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(order_id)))
            && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(org_id)))
            && sql_bind(&stmt, 3, SQL_SV(sv_from_cstr(staff_id)))
            && sql_bind(&stmt, 4, SQL_SV(sv_from_cstr(customer_id)))
            && sql_bind(&stmt, 5, SQL_SV(sv_from_cstr(order_number)))
            && sql_bind(&stmt, 6, SQL_SV(sv_from_cstr(currency)))
            && sql_bind(&stmt, 7, SQL_SV(sv_from_cstr(fxs)))
            && sql_bind(&stmt, 8, SQL_SV(sv_from_cstr(sub)))
            && sql_bind(&stmt, 9, SQL_SV(sv_from_cstr(sub)))
            && sql_bind(&stmt, 10, SQL_SV(sv_from_cstr(bkh)))
            && sql_final_step(&stmt)) {
            // inserted
        } else {
            fail = tr("checkout.err_save_order",
                      "មិនអាចរក្សាទុកការបញ្ជាទិញបានទេ");
        }
        sql_finalize(&stmt);
    }

    // Lines + stock movement.
    if (!fail) {
        static const char *const iq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = "INSERT INTO order_items "
                "(order_id, product_id, variant_id, unit_price_minor, "
                 "qty_milli, discount_minor, tax_minor, total_line_minor, "
                 "cogs_khr) "
                "VALUES (?, ?, NULL, ?, ?, 0, 0, ?, ?);",
            [SQL_MYSQL] = "INSERT INTO order_items "
                "(order_id, product_id, variant_id, unit_price_minor, "
                 "qty_milli, discount_minor, tax_minor, total_line_minor, "
                 "cogs_khr) "
                "VALUES (?, ?, NULL, ?, ?, 0, 0, ?, ?);",
            [SQL_POSTGRES] = "INSERT INTO order_items "
                "(order_id, product_id, variant_id, unit_price_minor, "
                 "qty_milli, discount_minor, tax_minor, total_line_minor, "
                 "cogs_khr) "
                "VALUES ($1, $2, NULL, $3, $4, 0, 0, $5, $6);",
        };
        static const char stock_sql[] =
            "SELECT id, quantity_milli FROM inventory_stocks "
            "WHERE product_id = ? AND deleted_at IS NULL "
            "ORDER BY CASE WHEN org_unit_id = ? THEN 0 ELSE 1 END, id;";
        static const char stock_pg[] =
            "SELECT id, quantity_milli FROM inventory_stocks "
            "WHERE product_id = $1 AND deleted_at IS NULL "
            "ORDER BY CASE WHEN org_unit_id = $2 THEN 0 ELSE 1 END, id;";
        static const char *const stock_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = stock_sql,
            [SQL_MYSQL]    = stock_sql,
            [SQL_POSTGRES] = stock_pg,
        };
        static const char *const dec_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "UPDATE inventory_stocks SET quantity_milli = "
                             "quantity_milli - ? WHERE id = ?;",
            [SQL_MYSQL]    = "UPDATE inventory_stocks SET quantity_milli = "
                             "quantity_milli - ? WHERE id = ?;",
            [SQL_POSTGRES] = "UPDATE inventory_stocks SET quantity_milli = "
                             "quantity_milli - $1 WHERE id = $2;",
        };
        static const char *const led_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = "INSERT INTO stock_ledger "
                "(stock_id, reference_type, reference_id, qty_change_milli, "
                 "balance_after_milli, unit_cost_khr, total_cost_khr, "
                 "created_by, note) "
                "VALUES (?, 'ORDER', ?, ?, ?, ?, ?, ?, ?);",
            [SQL_MYSQL] = "INSERT INTO stock_ledger "
                "(stock_id, reference_type, reference_id, qty_change_milli, "
                 "balance_after_milli, unit_cost_khr, total_cost_khr, "
                 "created_by, note) "
                "VALUES (?, 'ORDER', ?, ?, ?, ?, ?, ?, ?);",
            [SQL_POSTGRES] = "INSERT INTO stock_ledger "
                "(stock_id, reference_type, reference_id, qty_change_milli, "
                 "balance_after_milli, unit_cost_khr, total_cost_khr, "
                 "created_by, note) "
                "VALUES ($1, 'ORDER', $2, $3, $4, $5, $6, $7, $8);",
        };
        static const char alloc_sql[] =
            "INSERT INTO stock_lot_allocations "
            "(id, stock_ledger_id, lot_id, qty_milli, unit_cost_khr, "
             "total_cost_khr) VALUES (?, ?, ?, ?, ?, ?);";
        static const char alloc_pg[] =
            "INSERT INTO stock_lot_allocations "
            "(id, stock_ledger_id, lot_id, qty_milli, unit_cost_khr, "
             "total_cost_khr) VALUES ($1, $2, $3, $4, $5, $6);";
        static const char *const alloc_q[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = alloc_sql, [SQL_MYSQL] = alloc_sql,
            [SQL_POSTGRES] = alloc_pg,
        };

        for (size_t i = 0; i < cart.count && !fail; ++i) {
            const Shop_Cart_Item *it = &cart.items[i];
            if (!it->valid) continue;

            long long qty_milli = (long long) it->qty * 1000;
            long long line_minor = it->price_minor * it->qty;
            // Legacy COGS from the cart's product cost: the figure used
            // when the org's cost lots do not fully cover the line.
            long long legacy_cogs_khr = checkout_minor_to_khr(
                it->cost_minor * it->qty, usd);

            // Stock: prefer this org's rows, walk them greedily. The walk
            // runs before the order_items insert because the FIFO lots
            // decide this line's real COGS (0016_finance_core).
            Stock_Row rows[CHECKOUT_MAX_STOCK_ROWS];
            size_t n_rows = 0;
            long long available = 0;
            sql_stmt stmt = {0};
            if (sql_prepare(db, stock_q[db->lang], &stmt)
                && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(it->id)))
                && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(org_id)))) {
                while (sql_step(&stmt) == SQL_ROW
                       && n_rows < CHECKOUT_MAX_STOCK_ROWS) {
                    const char *sid = sql_col_text(&stmt, 0);
                    const char *sq = sql_col_text(&stmt, 1);
                    if (!sid) continue;
                    snprintf(rows[n_rows].id, sizeof(rows[n_rows].id), "%s",
                             sid);
                    rows[n_rows].milli = sq && sq[0] ? atoll(sq) : 0;
                    available += rows[n_rows].milli;
                    ++n_rows;
                }
            } else {
                fail = tr("checkout.err_read_stock",
                          "មិនអាចអានស្តុកបានទេ");
            }
            sql_finalize(&stmt);
            if (fail) break;

            if (available < qty_milli) {
                fail = tr("checkout.err_low_stock",
                          "ស្តុកមិនគ្រប់គ្រាន់សម្រាប់ការបញ្ជាទិញនេះ");
                break;
            }

            // FIFO only when the lots fully cover the line; otherwise the
            // legacy figure stands and the lots are left untouched.
            bool fifo_mode = qty_milli > 0
                && fifo_available_milli(db, org_id, it->id) >= qty_milli;
            long long line_cogs_khr = fifo_mode ? 0 : legacy_cogs_khr;
            long long need = qty_milli;
            long long unit_cost_khr =
                checkout_minor_to_khr(it->cost_minor, usd);
            for (size_t r = 0; r < n_rows && need > 0; ++r) {
                long long take = rows[r].milli < need
                    ? rows[r].milli : need;
                if (take <= 0) continue;
                long long balance = rows[r].milli - take;
                Fifo_Segment segs[FIFO_MAX_SEGMENTS];
                size_t nseg = 0;
                long long take_cost = 0;
                if (fifo_mode) {
                    char ferr[160] = {0};
                    take_cost = fifo_take(db, org_id, it->id, take,
                                          segs, &nseg, ferr, sizeof ferr);
                    if (take_cost < 0) {
                        fail = tr("checkout.err_fifo",
                                  "មិនអាចប្រើថ្លៃដើម FIFO បានទេ");
                        break;
                    }
                    line_cogs_khr += take_cost;
                }
                long long uc_val, tco_val;
                if (fifo_mode) {
                    uc_val = take > 0 ? (take_cost * 1000) / take : 0;
                    tco_val = -take_cost;
                } else {
                    uc_val = unit_cost_khr;
                    tco_val = -((unit_cost_khr * take + 500) / 1000);
                }
                const char *take_s = temp_sprintf("%lld", take);
                const char *chg_s = temp_sprintf("%lld", -take);
                const char *bal_s = temp_sprintf("%lld", balance);
                const char *uc_s = temp_sprintf("%lld", uc_val);
                const char *tco_s = temp_sprintf("%lld", tco_val);

                stmt = (sql_stmt) {0};
                if (sql_prepare(db, dec_q[db->lang], &stmt)
                    && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(take_s)))
                    && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(rows[r].id)))
                    && sql_final_step(&stmt)) {
                    // decremented
                } else {
                    fail = tr("checkout.err_dec_stock",
                              "មិនអាចកែប្រែស្តុកបានទេ");
                }
                sql_finalize(&stmt);
                if (fail) break;

                const char *note_txt =
                    temp_sprintf("%s %s",
                                 tr("checkout.order_note", "កម្មង់"),
                                 order_number);
                stmt = (sql_stmt) {0};
                if (sql_prepare(db, led_q[db->lang], &stmt)
                    && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(rows[r].id)))
                    && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(order_id)))
                    && sql_bind(&stmt, 3, SQL_SV(sv_from_cstr(chg_s)))
                    && sql_bind(&stmt, 4, SQL_SV(sv_from_cstr(bal_s)))
                    && sql_bind(&stmt, 5, SQL_SV(sv_from_cstr(uc_s)))
                    && sql_bind(&stmt, 6, SQL_SV(sv_from_cstr(tco_s)))
                    && sql_bind(&stmt, 7, SQL_SV(sv_from_cstr(actor_id)))
                    && sql_bind(&stmt, 8, SQL_SV(sv_from_cstr(note_txt)))
                    && sql_final_step(&stmt)) {
                    // ledger row
                } else {
                    fail = tr("checkout.err_ledger",
                              "មិនអាចកត់ត្រាបញ្ជីស្តុកបានទេ");
                }
                sql_finalize(&stmt);
                if (fail) break;

                // FIFO: link the consumed lots to this ledger row (the
                // ledger is append-only, so the cost was taken before it).
                if (fifo_mode && nseg > 0) {
                    char *ledger_id = audit_last_insert_id(db, "stock_ledger");
                    if (!ledger_id) {
                        fail = tr("checkout.err_ledger",
                                  "មិនអាចកត់ត្រាបញ្ជីស្តុកបានទេ");
                        break;
                    }
                    for (size_t s = 0; s < nseg; ++s) {
                        char alloc_id[37];
                        const char *aq = temp_sprintf("%lld",
                                                      segs[s].qty_milli);
                        const char *au2 = temp_sprintf("%lld",
                                                       segs[s].unit_cost_khr);
                        const char *at = temp_sprintf("%lld",
                                                      segs[s].total_cost_khr);
                        if (!webc_uuid(alloc_id)) {
                            fail = tr("checkout.err_ledger",
                                      "មិនអាចកត់ត្រាបញ្ជីស្តុកបានទេ");
                            break;
                        }
                        stmt = (sql_stmt) {0};
                        if (sql_prepare(db, alloc_q[db->lang], &stmt)
                            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(alloc_id)))
                            && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(ledger_id)))
                            && sql_bind(&stmt, 3, SQL_SV(sv_from_cstr(
                                    segs[s].lot_id)))
                            && sql_bind(&stmt, 4, SQL_SV(sv_from_cstr(aq)))
                            && sql_bind(&stmt, 5, SQL_SV(sv_from_cstr(au2)))
                            && sql_bind(&stmt, 6, SQL_SV(sv_from_cstr(at)))
                            && sql_final_step(&stmt)) {
                            // allocation row
                        } else {
                            fail = tr("checkout.err_ledger",
                                      "មិនអាចកត់ត្រាបញ្ជីស្តុកបានទេ");
                        }
                        sql_finalize(&stmt);
                        if (fail) break;
                    }
                    if (fail) break;
                }
                need -= take;
            }
            if (fail) break;

            // The line row: cogs_khr is the FIFO sum (or the legacy
            // figure) the ledger above already recorded.
            const char *unit = temp_sprintf("%lld", it->price_minor);
            const char *qty = temp_sprintf("%lld", qty_milli);
            const char *line = temp_sprintf("%lld", line_minor);
            const char *cogs = temp_sprintf("%lld", line_cogs_khr);
            stmt = (sql_stmt) {0};
            if (sql_prepare(db, iq[db->lang], &stmt)
                && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(order_id)))
                && sql_bind(&stmt, 2, SQL_SV(sv_from_cstr(it->id)))
                && sql_bind(&stmt, 3, SQL_SV(sv_from_cstr(unit)))
                && sql_bind(&stmt, 4, SQL_SV(sv_from_cstr(qty)))
                && sql_bind(&stmt, 5, SQL_SV(sv_from_cstr(line)))
                && sql_bind(&stmt, 6, SQL_SV(sv_from_cstr(cogs)))
                && sql_final_step(&stmt)) {
                // line stored
            } else {
                fail = tr("checkout.err_save_line",
                          "មិនអាចរក្សាទុកខ្សែទំនិញបានទេ");
            }
            sql_finalize(&stmt);
            if (fail) break;
            cogs_total += line_cogs_khr;
        }
    }

    // Delivery row carries the guest contact for staff fulfilment.
    if (!fail) {
        static const char *const dq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = "INSERT INTO deliveries "
                "(order_id, recipient_name, recipient_phone, "
                 "delivery_address) VALUES (?, ?, ?, ?);",
            [SQL_MYSQL] = "INSERT INTO deliveries "
                "(order_id, recipient_name, recipient_phone, "
                 "delivery_address) VALUES (?, ?, ?, ?);",
            [SQL_POSTGRES] = "INSERT INTO deliveries "
                "(order_id, recipient_name, recipient_phone, "
                 "delivery_address) VALUES ($1, $2, $3, $4);",
        };
        sql_stmt stmt = {0};
        if (sql_prepare(db, dq[db->lang], &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(order_id)))
            && sql_bind(&stmt, 2, SQL_SV(name))
            && sql_bind(&stmt, 3, SQL_SV(phone))
            && sql_bind(&stmt, 4, SQL_SV(addr))
            && sql_final_step(&stmt)) {
            // delivery row
        } else {
            fail = tr("checkout.err_delivery",
                      "មិនអាចកំណត់ការដឹកជញ្ជូនបានទេ");
        }
        sql_finalize(&stmt);
    }

    // Journal: one balanced POS_SALE entry in the same transaction
    // (0016_finance_core section 3: order + stock + FIFO lots + journal
    // are a single atomic event). Cash drawer debit (per currency
    // account), revenue credit, plus the FIFO COGS pair.
    if (!fail) {
        char jerr[192] = {0};
        char today[12] = {0};
        {
            time_t now = time(NULL);
            struct tm tmv;
            localtime_r(&now, &tmv);
            strftime(today, sizeof today, "%Y-%m-%d", &tmv);
        }
        Journal_Line jl[4];
        size_t nj = 0;
        jl[nj++] = (Journal_Line){ usd ? "COA_1011" : "COA_1010", 1,
                                   currency, subtotal, fx_x100,
                                   base_total_khr };
        jl[nj++] = (Journal_Line){ "COA_4010", 0, currency, subtotal,
                                   fx_x100, base_total_khr };
        if (cogs_total > 0) {
            jl[nj++] = (Journal_Line){ "COA_5010", 1, "KHR",
                                       cogs_total, 100, cogs_total };
            jl[nj++] = (Journal_Line){ "COA_1200", 0, "KHR",
                                       cogs_total, 100, cogs_total };
        }
        Journal_Result jr = journal_post(db, org_id, today, "POS_SALE",
                                         order_id, order_number, actor_id,
                                         jl, nj, jerr, sizeof jerr);
        if (jr == JOURNAL_VIOLATION) {
            fail = tr("checkout.err_journal",
                      "មិនអាចកត់ត្រាការលក់ក្នុងបញ្ជីរួមបានទេ");
        } else if (jr == JOURNAL_NO_PERIOD) {
            nob_log(NOB_WARNING,
                    "checkout %s: no fiscal period covers %s, journal skipped",
                    order_number, today);
        }
    }

    if (fail) {
        sql_txn_rollback(db);
        db_close(db);
        render_checkout(sc, &cart, name, phone, addr, note, fail);
        return;
    }
    if (!sql_txn_commit(db)) {
        db_close(db);
        serve_error(sc, 500);
        return;
    }
    {
        const char *keys[] = { "order_id", "order_number", "total_minor" };
        const char *vals[] = { order_id, order_number,
                               temp_sprintf("%lld", subtotal) };
        (void) shop_activity_log(db, sc, SHOP_ACT_PURCHASE,
                                 shop_activity_payload(keys, vals, 3));
    }
    db_close(db);

    // Empty the cart, then celebrate.
    shop_cart_save(sc, &(Shop_Cart) {0});
    http_render_redirect(sc, 303,
                         temp_sprintf("/order/%s", order_id));
}

// ---------------------------------------------------------------------------
// GET /order/<id> - guest confirmation (uuid id is the unguessable token)
// ---------------------------------------------------------------------------

// Confirmation-page line (data only; markup lives in the template).
typedef struct {
    const char *name;
    const char *qty;    // pre-formatted whole units
    const char *money;  // pre-formatted shop_money_minor()
} Order_Line;

void serve_shop_order(Serve_Context *sc) {
    Route_Id id = sc->route_id;
    if (id.kind == ID_NONE) { serve_error(sc, 404); return; }

    db_t *db = open_webc_db();
    if (!db) { serve_error(sc, 500); return; }

    char number[64] = {0}, status[40] = {0};
    char rname[128] = {0}, rphone[64] = {0}, raddr[256] = {0};
    char cur[8] = {0};
    long long total_minor = 0;
    char created[40] = {0};
    bool found = false;
    {
        static const char sql[] =
            "SELECT o.order_number, COALESCE(o.order_status_dict_id, ''), "
            "o.total_amount_minor, o.currency_code, o.created_at, "
            "COALESCE((SELECT recipient_name FROM deliveries "
            "          WHERE order_id = o.id LIMIT 1), ''), "
            "COALESCE((SELECT recipient_phone FROM deliveries "
            "          WHERE order_id = o.id LIMIT 1), ''), "
            "COALESCE((SELECT delivery_address FROM deliveries "
            "          WHERE order_id = o.id LIMIT 1), '') "
            "FROM orders o WHERE o.id = ? AND o.deleted_at IS NULL;";
        sql_stmt stmt = {0};
        if (sql_prepare(db, sql, &stmt)
            && sql_bind(&stmt, 1, SQL_SV(id.raw))
            && sql_step(&stmt) == SQL_ROW) {
            snprintf(number, sizeof(number), "%s",
                     sql_col_text(&stmt, 0) ? sql_col_text(&stmt, 0) : "");
            snprintf(status, sizeof(status), "%s",
                     sql_col_text(&stmt, 1) ? sql_col_text(&stmt, 1) : "");
            const char *t = sql_col_text(&stmt, 2);
            total_minor = t ? atoll(t) : 0;
            snprintf(cur, sizeof(cur), "%s",
                     sql_col_text(&stmt, 3) ? sql_col_text(&stmt, 3) : "KHR");
            snprintf(created, sizeof(created), "%s",
                     sql_col_text(&stmt, 4) ? sql_col_text(&stmt, 4) : "");
            snprintf(rname, sizeof(rname), "%s",
                     sql_col_text(&stmt, 5) ? sql_col_text(&stmt, 5) : "");
            snprintf(rphone, sizeof(rphone), "%s",
                     sql_col_text(&stmt, 6) ? sql_col_text(&stmt, 6) : "");
            snprintf(raddr, sizeof(raddr), "%s",
                     sql_col_text(&stmt, 7) ? sql_col_text(&stmt, 7) : "");
            found = true;
        }
        sql_finalize(&stmt);
    }

    // Lines (data only; the markup lives in display/shop/order.h.tt).
    struct { Order_Line *items; size_t count, capacity; } lines = {0};
    if (found) {
        static const char sql[] =
            "SELECT p.name, oi.unit_price_minor, oi.qty_milli, "
            "oi.total_line_minor "
            "FROM order_items oi JOIN products p ON p.id = oi.product_id "
            "WHERE oi.order_id = ? AND oi.deleted_at IS NULL "
            "ORDER BY oi.created_at, oi.id;";
        sql_stmt stmt = {0};
        if (sql_prepare(db, sql, &stmt)
            && sql_bind(&stmt, 1, SQL_SV(id.raw))) {
            while (sql_step(&stmt) == SQL_ROW) {
                const char *nm = sql_col_text(&stmt, 0)
                    ? sql_col_text(&stmt, 0) : "";
                const char *qm = sql_col_text(&stmt, 2);
                const char *tl = sql_col_text(&stmt, 3);
                Order_Line ln = {
                    .name = temp_strdup(nm),
                    .qty = temp_strdup(temp_sprintf(
                        "%lld", qm ? atoll(qm) / 1000 : 0)),
                    .money = shop_money_minor(tl ? atoll(tl) : 0, cur),
                };
                da_append(&lines, ln);
            }
        }
        sql_finalize(&stmt);
    }
    db_close(db);

    if (!found) { da_free(lines); serve_error(sc, 404); return; }

    String_Builder content = {0};
    shop_chrome_start(&content, sc, "/order");

    // Confirmation panel: display/shop/order.h.tt (design rule: state-driven
    // HTML belongs to a template).
String_Builder *sb = &content;
#include "build/h_to_html/shop/order.h"

    shop_chrome_end(&content);
    shop_render(sc, 200, number, &content);
    sb_free(content);
    da_free(lines);
}
