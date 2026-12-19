#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "people.h"

// =========================================================================
// /people: users master, their notes as child rows.
// Composition only -- column shapes come from the entity files, loading
// and rendering from master_child.c.
// =========================================================================

void serve_people(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table     = "notes_demo",
            .page_name = "notes",
            .title     = "Notes",
            .fk_column = "user_id",
            .id_column = "id",
            .crud_path = "/notes",
            .cols      = md_notes_columns,
        },
    };
    MD_MasterConfig config = {
        .table          = "users",
        .title          = "Users",
        .id_column      = "id",
        .crud_path      = "/users",
        .cols           = md_users_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
    };
    serve_master_child(sc, &config);
}
