#ifndef SHOP_ACTIVITY_H_
#define SHOP_ACTIVITY_H_

#include "src/db/db.h"
#include "src/http/serve.h"

// Storefront activity tracker. Every visitor (anonymous included) carries a
// long-lived `webc_vid` device cookie; VIEW/CART_TOUCH/PURCHASE/REVIEW/LIKE
// writes land in customer_interactions with kind + raw_payload JSON, and
// SQLite's 0014 triggers mirror the kind into customer_interaction_kinds.
// Admin mutations are audited separately in audit_logs (core/audit.h).

// customer_interactions.kind values (0014 interaction_kind_dicts).
enum {
    SHOP_ACT_REVIEW      = 0,
    SHOP_ACT_LIKE        = 1,
    SHOP_ACT_COMMENT     = 2,
    SHOP_ACT_CART_TOUCH  = 3,
    SHOP_ACT_VIEW        = 4,
    SHOP_ACT_SHARE       = 5,
    SHOP_ACT_PURCHASE    = 6,
    SHOP_ACT_CUSTOM      = 7,
};

// Read the visitor cookie, minting + queuing it when absent. Returns a
// request-scoped UUID string; never NULL (empty only on uuid failure).
const char *shop_visitor_id(Serve_Context *sc);

// Append one activity row. `payload` is a JSON object literal (the caller
// builds it with shop_activity_payload below). Returns false when the insert
// failed; storefront callers log and continue (tracking is best-effort).
bool shop_activity_log(db_t *db, Serve_Context *sc, int kind,
                       const char *payload);

// Build a small JSON object from up to `pairs` key/value pairs (value NULL
// becomes null). Returned pointer is request-scoped (temp allocation).
char *shop_activity_payload(const char *const *keys,
                            const char *const *values, size_t pairs);

#endif // !SHOP_ACTIVITY_H_
