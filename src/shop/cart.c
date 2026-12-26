#include "shop.h"

#include <stdlib.h>
#include <string.h>

#include "src/http/utils.h"
#include "src/i18n/i18n.h"
#include "src/db/db.h"
#include "src/shop/activity.h"

// Cookie cart: "id:qty,id:qty,..." - HttpOnly, no server state. Every load
// re-validates against the DB (unknown/deleted products become invalid
// lines and are dropped on the next save).

static bool id_valid(String_View s) {
    if (s.count == 0 || s.count > 39) return false;
    for (size_t i = 0; i < s.count; ++i) {
        char c = s.data[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
               || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) return false;
    }
    return true;
}

static int qty_parse(String_View s, int fallback) {
    if (s.count == 0 || s.count > 6) return fallback;
    int v = 0;
    for (size_t i = 0; i < s.count; ++i) {
        if (s.data[i] < '0' || s.data[i] > '9') return fallback;
        v = v * 10 + (s.data[i] - '0');
        if (v > 999999) return 999999;
    }
    return v;
}

void shop_cart_load(Serve_Context *sc, Shop_Cart *cart) {
    memset(cart, 0, sizeof(*cart));
    String_View raw = {0};
    if (!http_cookie_find(sc, CART_COOKIE, &raw) || raw.count == 0) return;

    String_View rest = raw;
    while (rest.count > 0 && cart->count < CART_MAX) {
        String_View pair = sv_chop_by_delim(&rest, ',');
        String_View idsv = sv_chop_by_delim(&pair, ':');
        if (!id_valid(idsv)) continue;
        int qty = qty_parse(pair, 0);
        if (qty < 1) continue;
        // Merge duplicates instead of trusting the sender.
        bool merged = false;
        for (size_t i = 0; i < cart->count; ++i) {
            Shop_Cart_Item *it = &cart->items[i];
            if (strlen(it->id) == idsv.count
                && memcmp(it->id, idsv.data, idsv.count) == 0) {
                if (it->qty <= 999 - qty) it->qty += qty; else it->qty = 999;
                merged = true;
                break;
            }
        }
        if (merged) continue;
        Shop_Cart_Item *it = &cart->items[cart->count++];
        memset(it, 0, sizeof(*it));
        memcpy(it->id, idsv.data, idsv.count);
        it->qty = qty > 999 ? 999 : qty;
    }

    // Enrich with live DB data (name/price/stock) - one open, N statements.
    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) return;
    static const char sql[] =
        "SELECT p.name, p.sku, p.base_price_minor, p.cost_price_minor, "
        "p.base_currency, "
        "COALESCE((SELECT SUM(s.quantity_milli) FROM inventory_stocks s "
        "          WHERE s.product_id = p.id AND s.deleted_at IS NULL), 0), "
        "(SELECT i.image FROM product_images i "
        "  WHERE i.product_id = p.id AND i.deleted_at IS NULL "
        "  ORDER BY i.sort_order, i.created_at LIMIT 1) "
        "FROM products p WHERE p.id = ? AND p.deleted_at IS NULL;";
    for (size_t i = 0; i < cart->count; ++i) {
        Shop_Cart_Item *it = &cart->items[i];
        sql_stmt stmt = {0};
        if (sql_prepare(db, sql, &stmt)
            && sql_bind(&stmt, 1, SQL_SV(sv_from_parts(it->id, strlen(it->id))))
            && sql_step(&stmt) == SQL_ROW) {
            snprintf(it->name, sizeof(it->name), "%s",
                     sql_col_text(&stmt, 0) ? sql_col_text(&stmt, 0) : "");
            snprintf(it->sku, sizeof(it->sku), "%s",
                     sql_col_text(&stmt, 1) ? sql_col_text(&stmt, 1) : "");
            const char *p = sql_col_text(&stmt, 2);
            const char *c = sql_col_text(&stmt, 3);
            snprintf(it->cur, sizeof(it->cur), "%s",
                     sql_col_text(&stmt, 4) ? sql_col_text(&stmt, 4) : "KHR");
            const char *s = sql_col_text(&stmt, 5);
            it->price_minor = p ? atoll(p) : 0;
            it->cost_minor = c ? atoll(c) : 0;
            it->stock_milli = s ? atoll(s) : 0;
            const char *img = sql_col_text(&stmt, 6);
            snprintf(it->image, sizeof(it->image), "%s", img ? img : "");
            it->valid = true;
            if (!cart->cur[0]) {
                snprintf(cart->cur, sizeof(cart->cur), "%s", it->cur);
            }
            cart->subtotal_minor += it->price_minor * it->qty;
        }
        sql_finalize(&stmt);
    }
    db_release(db);
}

void shop_cart_save(Serve_Context *sc, const Shop_Cart *cart) {
    char buf[3600];
    size_t n = 0;
    bool any = false;
    for (size_t i = 0; i < cart->count && n + 48 < sizeof(buf); ++i) {
        const Shop_Cart_Item *it = &cart->items[i];
        if (!it->valid) continue;
        if (any) buf[n++] = ',';
        n += (size_t) snprintf(buf + n, sizeof(buf) - n, "%s:%d",
                               it->id, it->qty);
        any = true;
    }
    if (!any) {
        http_set_cookie(sc, CART_COOKIE "=; Path=/; HttpOnly; Max-Age=0");
        return;
    }
    http_set_cookie(sc, temp_sprintf(
        CART_COOKIE "=%s; Path=/; HttpOnly; SameSite=Lax; Max-Age=2592000",
        buf));
}

// A ?redirect= carried in the POST body (hidden input), same open-redirect
// guard as http_redirect_target.
static const char *body_redirect(Serve_Context *sc, const char *fallback) {
    String_View req = sb_to_sv(sc->request);
    String_View body = sb_to_sv(sc->body);
    String_View t = form_text(req, body, "redirect");
    if (t.count > 1 && t.data[0] == '/'
        && t.data[1] != '/' && t.data[1] != '\\') {
        return temp_sprintf("%.*s", (int) t.count, t.data);
    }
    return fallback;
}

static bool form_pid(Serve_Context *sc, String_View *pid) {
    *pid = form_text(sb_to_sv(sc->request), sb_to_sv(sc->body), "product_id");
    return id_valid(*pid);
}

// Storefront activity: cart touches are tracked for every visitor (guest
// included) so the admin tracker can see intent, not just completed sales.
static void log_cart_activity(Serve_Context *sc, String_View pid,
                              int qty, const char *action) {
    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) return;
    const char *keys[] = { "product_id", "qty", "action" };
    const char *vals[] = {
        temp_sprintf("%.*s", (int) pid.count, pid.data),
        temp_sprintf("%d", qty),
        action,
    };
    (void) shop_activity_log(db, sc, SHOP_ACT_CART_TOUCH,
                             shop_activity_payload(keys, vals, 3));
    db_release(db);
}

// ---------------------------------------------------------------------------
// GET /cart
// ---------------------------------------------------------------------------

void serve_shop_cart(Serve_Context *sc) {
    Shop_Cart cart = {0};
    shop_cart_load(sc, &cart);

    String_Builder content = {0};
    shop_chrome_start(&content, sc, "/cart");

    // Cart body: display/shop/cart.h.tt (design rule: state-driven HTML
    // belongs to a template).
String_Builder *sb = &content;
#include "build/h_to_html/shop/cart.h"

    shop_chrome_end(&content);
    shop_render(sc, 200, tr("cart.title", "រទេះទំនិញ"), &content);
    sb_free(content);
}

// ---------------------------------------------------------------------------
// POST /cart/add, /cart/buynow, /cart/update, /cart/remove
// ---------------------------------------------------------------------------

// Reads product_id + qty from the body and loads the product row; false when
// the id is malformed or the product is gone (caller answers 404).
static bool load_posted_product(Serve_Context *sc, String_View *pid,
                                int *qty, char *name, size_t name_sz,
                                char *sku, size_t sku_sz,
                                long long *price, long long *cost,
                                long long *stock) {
    String_View qv = form_text(sb_to_sv(sc->request), sb_to_sv(sc->body),
                               "qty");
    *qty = qty_parse(qv, 1);

    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) return false;
    static const char sql[] =
        "SELECT p.name, p.sku, p.base_price_minor, p.cost_price_minor, "
        "COALESCE((SELECT SUM(s.quantity_milli) FROM inventory_stocks s "
        "          WHERE s.product_id = p.id AND s.deleted_at IS NULL), 0) "
        "FROM products p WHERE p.id = ? AND p.deleted_at IS NULL;";
    bool found = false;
    sql_stmt stmt = {0};
    if (sql_prepare(db, sql, &stmt)
        && sql_bind(&stmt, 1, SQL_SV(*pid))
        && sql_step(&stmt) == SQL_ROW) {
        snprintf(name, name_sz, "%s",
                 sql_col_text(&stmt, 0) ? sql_col_text(&stmt, 0) : "");
        snprintf(sku, sku_sz, "%s",
                 sql_col_text(&stmt, 1) ? sql_col_text(&stmt, 1) : "");
        const char *p = sql_col_text(&stmt, 2);
        const char *c = sql_col_text(&stmt, 3);
        const char *s = sql_col_text(&stmt, 4);
        *price = p ? atoll(p) : 0;
        *cost = c ? atoll(c) : 0;
        *stock = s ? atoll(s) : 0;
        found = true;
    }
    sql_finalize(&stmt);
    db_release(db);
    return found;
}

static void cart_add_common(Serve_Context *sc, bool replace_whole_cart,
                            const char *after) {
    String_View pid = {0};
    if (!form_pid(sc, &pid)) { serve_error(sc, 400); return; }

    char name[160] = {0}, sku[64] = {0};
    long long price = 0, cost = 0, stock = 0;
    int qty = 1;
    if (!load_posted_product(sc, &pid, &qty, name, sizeof(name),
                             sku, sizeof(sku), &price, &cost, &stock)) {
        serve_error(sc, 404);
        return;
    }
    if (qty < 1) qty = 1;
    if (qty > 999) qty = 999;

    Shop_Cart cart = {0};
    if (!replace_whole_cart) shop_cart_load(sc, &cart);

    Shop_Cart_Item *slot = NULL;
    for (size_t i = 0; i < cart.count; ++i) {
        Shop_Cart_Item *it = &cart.items[i];
        if (strlen(it->id) == pid.count
            && memcmp(it->id, pid.data, pid.count) == 0) {
            slot = it;
            break;
        }
    }
    if (slot) {
        slot->qty = slot->qty <= 999 - qty ? slot->qty + qty : 999;
        slot->valid = true;
    } else if (cart.count < CART_MAX) {
        slot = &cart.items[cart.count++];
        memset(slot, 0, sizeof(*slot));
        memcpy(slot->id, pid.data, pid.count);
        slot->qty = qty;
        slot->valid = true;
    } else {
        serve_error(sc, 400);  // cart cookie is full
        return;
    }

    shop_cart_save(sc, &cart);
    log_cart_activity(sc, pid, qty, replace_whole_cart ? "BUYNOW" : "ADD");
    http_render_redirect(sc, 303, body_redirect(sc, after));
}

void serve_shop_cart_add(Serve_Context *sc) {
    cart_add_common(sc, false, "/cart");
}

void serve_shop_cart_buynow(Serve_Context *sc) {
    // Buy now = the cart becomes exactly this one line, straight to checkout.
    cart_add_common(sc, true, "/checkout");
}

void serve_shop_cart_update(Serve_Context *sc) {
    String_View pid = {0};
    if (!form_pid(sc, &pid)) { serve_error(sc, 400); return; }
    String_View qv = form_text(sb_to_sv(sc->request), sb_to_sv(sc->body),
                               "qty");
    int qty = qty_parse(qv, 1);
    if (qty > 999) qty = 999;

    Shop_Cart cart = {0};
    shop_cart_load(sc, &cart);
    for (size_t i = 0; i < cart.count; ++i) {
        Shop_Cart_Item *it = &cart.items[i];
        if (strlen(it->id) == pid.count
            && memcmp(it->id, pid.data, pid.count) == 0) {
            if (qty < 1) {  // qty 0 removes the line
                for (size_t j = i + 1; j < cart.count; ++j)
                    cart.items[j - 1] = cart.items[j];
                --cart.count;
            } else {
                it->qty = qty;
            }
            break;
        }
    }
    shop_cart_save(sc, &cart);
    log_cart_activity(sc, pid, qty, qty < 1 ? "REMOVE" : "UPDATE");
    http_render_redirect(sc, 303, body_redirect(sc, "/cart"));
}

void serve_shop_cart_remove(Serve_Context *sc) {
    String_View pid = {0};
    if (!form_pid(sc, &pid)) { serve_error(sc, 400); return; }

    Shop_Cart cart = {0};
    shop_cart_load(sc, &cart);
    for (size_t i = 0; i < cart.count; ++i) {
        Shop_Cart_Item *it = &cart.items[i];
        if (strlen(it->id) == pid.count
            && memcmp(it->id, pid.data, pid.count) == 0) {
            for (size_t j = i + 1; j < cart.count; ++j)
                cart.items[j - 1] = cart.items[j];
            --cart.count;
            break;
        }
    }
    shop_cart_save(sc, &cart);
    log_cart_activity(sc, pid, 0, "REMOVE");
    http_render_redirect(sc, 303, body_redirect(sc, "/cart"));
}
