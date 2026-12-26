#include "product_images.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/core/audit.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields pim_fields = SQL_FIELDS_INIT(
    { "kind",       SQLF_TEXT },
    { "image",      SQLF_TEXT },
    { "name",       FLD_OPT|SQLF_NULL_EMPTY },
    { "sort_order", FLD_OPT|SQLF_INT0 },
    { "product_id", FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// product_images rows: created/edited from the /pos/products Pictures
// child tab (product_id rides the form's query string).
//
// The fixed kind enum (MAIN/GALLERY/DETAIL/PACKAGE) is validated here on
// every dialect - the DB CHECK is enforced by sqlite and MySQL 8 but
// parsed and ignored by MariaDB. Create is hand-written (not SERVE_CREATE)
// because the shared macros can only 400 on a MISSING key or on values[0]:
// a picture without a file part, or with a garbage kind, must answer 400
// BEFORE any row is attempted. Update keeps the macro path - an untouched
// file input posts an empty part and COALESCE keeps the stored image.
// =========================================================================

static bool pim_kind_valid(String_View kind) {
    for (size_t i = 0; pim_kind_choices[i] != NULL; ++i) {
        if (sv_eq(kind, sv_from_cstr(pim_kind_choices[i]))) return true;
    }
    return false;
}

const char *pim_kind_choices[] = { "MAIN", "GALLERY", "DETAIL", "PACKAGE", NULL };

static bool create_product_image(db_t *db, const char *id,
                                 String_View *values, size_t count)
{
    if (count < 5 || !pim_kind_valid(values[0])) return false;
    static const char q[] =
        "INSERT INTO product_images "
        "(id, kind, image, name, sort_order, product_id) "
        "VALUES (?, ?, ?, ?, ?, ?);";
    return sql_exec(db, q, SQL_SV(sv_from_cstr(id)),
        sql_field_val(&pim_fields.items[0], values[0]),
        sql_field_val(&pim_fields.items[1], values[1]),
        sql_field_val(&pim_fields.items[2], values[2]),
        sql_field_val(&pim_fields.items[3], values[3]),
        sql_field_val(&pim_fields.items[4], values[4]));
}

static bool update_product_image(db_t *db, String_View *values, size_t count,
                                 String_View id)
{
    if (count < 5 || !pim_kind_valid(values[0])) return false;
    static const char q[] = "UPDATE product_images SET "
                            "kind = COALESCE(NULLIF(?, ''), kind), "
                            "image = COALESCE(NULLIF(?, ''), image), "
                            "name = COALESCE(NULLIF(?, ''), name), "
                            "sort_order = COALESCE(?, sort_order) "
                            "WHERE id = ?;";
    return sql_exec(db, q,
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        sql_null_or_int(values[3]),
        SQL_SV(id));
}

static bool soft_delete_product_image(db_t *db, String_View id) {
    static const char q[] = "UPDATE product_images "
                            "SET deleted_at = @NOW_UTC "
                            "WHERE id = ?;";
    return sql_exec(db, q, SQL_SV(id));
}

static bool restore_product_image(db_t *db, String_View id) {
    static const char q[] = "UPDATE product_images SET deleted_at = NULL "
                            "WHERE id = ?;";
    return sql_exec(db, q, SQL_SV(id));
}

// kind + image are required and must be NON-EMPTY on create (an untouched
// file input posts an empty part); name, sort_order and the product_id FK
// are optional (body first, then the child form's ?product_id= query).

void serve_pos_product_images_create(Serve_Context *sc) {
    Nob_String_View req_sv  = sb_to_sv(sc->request);
    Nob_String_View body_sv = sb_to_sv(sc->body);
    Form_Field kind_fld     = {0};

    if (!form_get(req_sv, body_sv, "kind", &kind_fld)
        || !pim_kind_valid(kind_fld.value)) {
        serve_error(sc, 400);
        return;
    }

    size_t field_count      = pim_fields.count;
    Nob_String_View values[field_count];

    SERVE_EXTRACT_FIELDS(sc, body_sv, values, pim_fields);

    // Present but empty = no picture uploaded (or a blank kind).
    if (values[1].count == 0 || !pim_kind_valid(values[0])) {
        serve_error(sc, 400);
        return;
    }

    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) {
        serve_error(sc, 500);
        return;
    }
    if (!sql_txn_begin(db)) {
        db_release(db);
        serve_error(sc, 500);
        return;
    }
    char id[37] = {0};
    bool ok = webc_uuid(id)
        && create_product_image(db, id, values, field_count);
    if (ok) {
        char *audit_new = audit_snapshot(db, "product_images", id);
        ok = audit_log(db, sc, "product_images", id, "INSERT",
                       NULL, audit_new, NULL);
    }
    if (ok) { sql_txn_commit(db); }
    else { sql_txn_rollback(db); }
    db_release(db);

    if (!ok) {
        serve_error(sc, 500);
        return;
    }
    http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/products"));
}

SERVE_UPDATE(pos_product_images, product_image, pim_fields)
SERVE_SOFT_DELETE(pos_product_images, product_image)
