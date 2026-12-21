#ifndef SRC_SHOP_H_
#define SRC_SHOP_H_

#include "src/http/serve.h"

// Storefront (Phase 11): public catalog at /, cookie-backed cart, guest
// checkout. Orders enter the system only through serve_shop_checkout_post
// (server-computed prices/totals) or behind auth_gate() at /pos for staff -
// nothing else inserts orders.

void serve_shop_index(Serve_Context *sc);         // GET  /
void serve_shop_product(Serve_Context *sc);       // GET  /product/<id>
void serve_shop_product_review(Serve_Context *sc); // POST /product/<id>/review (login-gated)
void serve_shop_review_like(Serve_Context *sc);    // POST /review/<id>/like (login-gated)
void serve_shop_cart(Serve_Context *sc);          // GET  /cart
void serve_shop_cart_add(Serve_Context *sc);      // POST /cart/add
void serve_shop_cart_buynow(Serve_Context *sc);   // POST /cart/buynow
void serve_shop_cart_update(Serve_Context *sc);   // POST /cart/update
void serve_shop_cart_remove(Serve_Context *sc);   // POST /cart/remove
void serve_shop_checkout(Serve_Context *sc);      // GET  /checkout
void serve_shop_checkout_post(Serve_Context *sc); // POST /checkout
void serve_shop_order(Serve_Context *sc);         // GET  /order/<id>

// -- shared page chrome (public layout - no admin sidebar) ----------------
const char *shop_name(void);   // configured pos.shop_name (fallback "POS")
void sb_append_first_glyph(String_Builder *sb, const char *name);
void shop_render(Serve_Context *sc, int status, const char *title,
                 String_Builder *content);
void shop_chrome_start(String_Builder *sb, Serve_Context *sc,
                       const char *active);   // <body> + header nav
void shop_chrome_end(String_Builder *sb);     // footer + closing tags
// Format an integer MINOR-unit amount for display: USD cents -> "12.34 $",
// KHR riels (minor == major) -> "1234៛". `currency` NULL/"" counts as KHR.
const char *shop_money_minor(long long minor, const char *currency);

// -- cart ------------------------------------------------------------------
// Cookie format: "id:qty,id:qty,..." (url-safe, HttpOnly). Every read
// validates ids against the DB; unknown/deleted products render as skipped
// lines. Subtotal is summed from live base_price_minor values.
#define CART_COOKIE "webc_cart"
#define CART_MAX 40

typedef struct {
    char   id[40];
    int    qty;
    bool   valid;      // product exists and is not deleted
    char   name[160];
    char   sku[64];
    char   cur[8];     // products.base_currency (KHR / USD)
    long long price_minor;  // products.base_price_minor (+variant delta,
                            // resolved at checkout - display uses it too)
    long long cost_minor;   // products.cost_price_minor (checkout only)
    long long stock_milli;  // SUM(inventory_stocks.quantity_milli)
    char   image[256];     // first product image ("" when none)
} Shop_Cart_Item;

typedef struct {
    Shop_Cart_Item items[CART_MAX];
    size_t count;
    char   cur[8];           // first valid line's currency (display only)
    long long subtotal_minor;  // filled by shop_cart_load()
} Shop_Cart;

void shop_cart_load(Serve_Context *sc, Shop_Cart *cart);
void shop_cart_save(Serve_Context *sc, const Shop_Cart *cart); // queues Set-Cookie

#endif  // SRC_SHOP_H_
