#ifndef POS_GEO_H_
#define POS_GEO_H_

#include "src/layout/master_child.h"

void serve_pos_provinces(Serve_Context *sc);
void serve_pos_provinces_create(Serve_Context *sc);
void serve_pos_provinces_update(Serve_Context *sc);
void serve_pos_provinces_soft_delete(Serve_Context *sc);
void serve_pos_provinces_restore(Serve_Context *sc);

void serve_pos_districts(Serve_Context *sc);
void serve_pos_districts_create(Serve_Context *sc);
void serve_pos_districts_update(Serve_Context *sc);
void serve_pos_districts_soft_delete(Serve_Context *sc);
void serve_pos_districts_restore(Serve_Context *sc);

void serve_pos_communes(Serve_Context *sc);
void serve_pos_communes_create(Serve_Context *sc);
void serve_pos_communes_update(Serve_Context *sc);
void serve_pos_communes_soft_delete(Serve_Context *sc);
void serve_pos_communes_restore(Serve_Context *sc);

void serve_pos_villages(Serve_Context *sc);   /* read_only: GET route only */

/* The cascading village picker (province -> district -> commune ->
 * village). md_cascade_json() - declared in master_child.h, so the layout
 * engine can ask for it without including this header - is the compact
 * ancestor dataset embedded once per form; serve_geo_villages_options() is
 * the lazy village half, served from /geo/villages?commune=<id>. */
void serve_geo_villages_options(Serve_Context *sc);
void serve_pos_geo_workspace(Serve_Context *sc);

const char *geo_cascade_json_for_village(db_t *db, const char *village_id);

extern MD_Columns md_provinces_columns;
extern MD_Columns md_districts_columns;
extern MD_Columns md_communes_columns;
extern MD_Columns md_villages_columns;

#endif // !POS_GEO_H_
