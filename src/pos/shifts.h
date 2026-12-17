#ifndef POS_SHIFTS_H_
#define POS_SHIFTS_H_

#include "src/layout/master_child.h"

/* /pos/shifts: pos_shifts master-only page (no children). opened_at
 * rides its column default (form-less); closing happens via the status
 * column. No delete/restore: shifts are financial history (no
 * deleted_at). */
void serve_pos_shifts(Serve_Context *sc);
void serve_pos_shifts_create(Serve_Context *sc);
void serve_pos_shifts_update(Serve_Context *sc);

extern MD_Columns md_shifts_columns;
/* shift as a child tab under /pos/staff (staff_id via query) */
extern MD_Columns md_shifts_child_columns;

#endif // !POS_SHIFTS_H_
