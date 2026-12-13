#ifndef POS_DELIVERIES_H_
#define POS_DELIVERIES_H_

#include "src/layout/master_child.h"

/* deliveries: child entity of /pos/orders (fk = order_id via the child
 * forms' query string; order_id is UNIQUE -- one delivery per order).
 * Write routes stay child-scoped; GET /pos/deliveries is the read-only
 * list page the dashboard queue deep-links into (?status=pending). */
void serve_pos_deliveries(Serve_Context *sc);
void serve_pos_deliveries_create(Serve_Context *sc);
void serve_pos_deliveries_update(Serve_Context *sc);
void serve_pos_deliveries_soft_delete(Serve_Context *sc);
void serve_pos_deliveries_restore(Serve_Context *sc);
void serve_pos_deliveries_delete(Serve_Context *sc);

/* Column shape shared with the /pos/orders Delivery child tab. */
extern MD_Column md_pos_delivery_columns[];
extern const size_t md_pos_delivery_columns_count;

#endif // !POS_DELIVERIES_H_
