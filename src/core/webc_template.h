// template_runtime.h
#pragma once

#ifndef WEBC_TEMPLATE_H
#define WEBC_TEMPLATE_H

#include "third_party/nob/nob.h"
#include "src/core/audit.h"
#include "src/http/utils.h"
#include "src/layout/paging.h"
#include <string.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>

#define gvar static
#define internal static
#define local static

/* Phase 5 soft-delete/restore cascades (src/layout/master_child.c): the
 * old trg_soft_del_* / trg_restore_* trigger bodies, keyed by the audit
 * table name. Unknown tables are a no-op; both run inside the caller's
 * transaction. Declared here so every SERVE_SOFT_DELETE expansion sees
 * them (master_child.h repeats the pair for its own users). */
bool md_soft_delete_cascade(db_t *db, const char *table, String_View id);
bool md_restore_cascade(db_t *db, const char *table, String_View id);

/* Phase 7: village_id foreign keys now cross from the primary DB into the
 * isolated geo DB, so form writes validate the key in C via the geo handle.
 * Implemented in src/pos/geo.c. */
bool geo_village_valid(String_View id);

// =========================================================================
// Helper macros for tt template
// =========================================================================

// windows.h predefines OUT as an empty object-like macro; this header wants
// it as the append macro below. Drop theirs first so the two definitions do
// not collide on Windows (nothing after this point uses the Windows OUT).
#ifdef OUT
#undef OUT
#endif
#define OUT(buf, size)     nob_sb_append_buf(sb, buf, size);
#define STR(x)             nob_sb_append_cstr(sb, (x) ? (x) : "");
#define INT(x)             nob_sb_appendf(sb, "%d", (x));
#define CLS(cond, t, f)    nob_sb_append_cstr(sb, (cond) ? (t) : (f));
#define NAV_ACTIVE(prefix) (strncmp((current_path), (prefix), strlen(prefix)) == 0)
#define ESCAPED(x)         sb_append_html_escaped(sb, (x) ? (x) : "");
#define CURRENT_PATH       current_path
#define PAGE_TITLE         page_title

#define PAGE_BEGIN(sc, title, route)                 \
    Nob_String_Builder *sb = &(sc)->body;            \
    const char *page_title = (title);                \
    const char *current_path = (route);              \
    render_page_header(sb, page_title, current_path)

#define PAGE_END(sc) \
    render_page_footer(&(sc)->body)

// =========================================================================
// Dynamic CRUD with Zero Limits (Loop-based)
// =========================================================================

#define SERVE_READ(plural, Plural_Type)                                   \
    void serve_##plural##_read(Serve_Context *sc) {                       \
        Plural_Type dt = {0};                                             \
        Page_Info page_info = {0};                                        \
        bool fragment = page_fragment_requested(sc->query_string);        \
        page_info_parse_session(&page_info, sc, sc->query_string, "page");   \
        db_t *db = db_acquire(DB_PRIMARY);                                        \
        if (!db) { serve_error(sc, 500); return; }                        \
        bool ok = false;                                                  \
        if (count_##plural(db, &page_info.total)) {                       \
            page_info_finish(&page_info, page_info.total);                \
            ok = read_##plural(db, &dt, &page_info);                      \
        }                                                                 \
        db_release(db);                                                     \
        if (!ok) {                                                        \
            free(dt.items);                                               \
            serve_error(sc, 500);                                         \
            return;                                                       \
        }                                                                 \
        sc->body.count = 0;                                               \
        render_##plural##_page(sc, dt, page_info, fragment);              \
        free(dt.items);                                                   \
        http_render_response(sc, 200, "text/html", sb_to_sv(sc->body));   \
    }

// Extract one form field (urlencoded or multipart). File uploads are
// compressed/stored and values[i] is replaced with the URL the image will be
// served from. `on_miss` runs when the key is absent from the body; it may
// `return` (required fields answer 400) or fall back to another source.
#define SERVE_EXTRACT_ONE(sc, body_sv, values, i_, key_, on_miss)               \
    do {                                                                        \
        Nob_String_View req_sv_ = sb_to_sv((sc)->request);                      \
        (values)[i_] = (Nob_String_View){0};                                    \
        Form_Field field_ = {0};                                                \
        if (!form_get(req_sv_, (body_sv), (key_), &field_)) {                   \
            on_miss                                                             \
        } else {                                                                \
            (values)[i_] = field_.value;                                        \
            if (field_.kind == FIELD_FILE && field_.value.count > 0) {          \
                switch (save_uploaded_image(&(values)[i_])) {                   \
                case UPLOAD_OK: break;                                          \
                case UPLOAD_TOO_LARGE:                                          \
                    fprintf(stderr, "ERROR: upload rejected: image exceeds %d bytes\n", \
                            MAX_UPLOAD_IMAGE_SIZE);                             \
                    serve_error((sc), 413);                                     \
                    return;                                                     \
                case UPLOAD_NOT_IMAGE:                                          \
                    fprintf(stderr, "ERROR: upload rejected: not a decodable "  \
                            "png/jpeg/gif/webp image\n");                       \
                    serve_error((sc), 400);                                     \
                    return;                                                     \
                case UPLOAD_IO_ERROR:                                           \
                    serve_error((sc), 500);                                     \
                    return;                                                     \
                }                                                               \
            }                                                                   \
        }                                                                       \
    } while (0)

// Extract every form field (urlencoded or multipart) in table order.
// FLD_OPT fields fall back body -> query string -> "" (the master-detail
// FK case: `POST /notes/create?user_id=<uuid>`); required fields answer
// 400 when their key is absent. A PRESENT-but-empty optional body value
// must not shadow the query string - child add-row forms post every
// column of their shared config, so the FK otherwise arrives as "". The
// query only overrides when it carries the key; without it the body value
// is kept verbatim, so an empty input still reads "" (non-NULL driver
// data) and an absent key still reads NULL.
#define SERVE_EXTRACT_FIELDS(sc, body_sv, values, fields)            \
    do {                                                             \
        for (size_t i_ = 0; i_ < (fields).count; ++i_) {             \
            bool opt_ = ((fields).items[i_].flags & FLD_OPT) != 0;   \
            SERVE_EXTRACT_ONE(sc, body_sv, values, i_,               \
                (fields).items[i_].name,                             \
                { if (opt_) { (values)[i_] = (Nob_String_View){0}; } \
                  else { serve_error((sc), 400); return; } });       \
            if (opt_ && (values)[i_].count == 0) {                   \
                String_View qv_ = {0};                               \
                if (form_find((sc)->query_string,                    \
                              (fields).items[i_].name, &qv_)) {      \
                    (values)[i_] = qv_;                              \
                }                                                    \
            }                                                        \
        }                                                            \
    } while (0)

#define SERVE_CREATE(plural, singular, fields)                              \
    void serve_##plural##_create(Serve_Context *sc) {                       \
        size_t field_count = (fields).count;                                \
        Nob_String_View values[field_count];                                \
        char time_buf_[field_count][6];                                     \
        Nob_String_View body_sv = sb_to_sv(sc->body);                       \
                                                                            \
        SERVE_EXTRACT_FIELDS(sc, body_sv, values, fields);                  \
        bool has_nonempty_ = false;                                         \
        for (size_t k_ = 0; k_ < field_count; ++k_) {                       \
            unsigned fl_ = (fields).items[k_].flags;                        \
            if (values[k_].count != 0 && (fl_ & FLD_DATE)                   \
                && !sql_valid_date(values[k_])) {                           \
                serve_error(sc, 400);                                       \
                return;                                                     \
            }                                                               \
            if (values[k_].count != 0 && (fl_ & FLD_TIME)) {                \
                if (!sql_canonical_time(values[k_], time_buf_[k_])) {       \
                    serve_error(sc, 400);                                   \
                        return;                                             \
                }                                                           \
                values[k_] = nob_sv_from_cstr(time_buf_[k_]);               \
            }                                                               \
            if (fl_ & FLD_NONEMPTY) {                                       \
                has_nonempty_ = true;                                       \
                if (values[k_].count == 0) {                                \
                    serve_error(sc, 400);                                   \
                    return;                                                 \
                }                                                           \
            }                                                               \
            if (values[k_].count != 0 && (fields).items[k_].name != NULL   \
                && strcmp((fields).items[k_].name, "village_id") == 0       \
                && !geo_village_valid(values[k_])) {                        \
                serve_error(sc, 400);                                       \
                return;                                                     \
            }                                                               \
        }                                                                   \
        /* Only the first required field must be non-empty (the form's      \
         * primary input); the rest of the required set only has to be      \
         * PRESENT - the extraction loop already enforced that. */          \
        if (!has_nonempty_) {                                               \
            for (size_t k_ = 0; k_ < field_count; ++k_) {                   \
                if ((fields).items[k_].flags & FLD_OPT) continue;           \
                if (values[k_].count == 0) {                                \
                    serve_error(sc, 400);                                   \
                    return;                                                 \
                }                                                           \
                break;                                                      \
            }                                                               \
        }                                                                   \
                                                                            \
        db_t *db = db_acquire(DB_PRIMARY);                                          \
        if (!db) { serve_error(sc, 500); return; }                          \
        if (!sql_txn_begin(db)) {                                           \
            db_release(db);                                                   \
            serve_error(sc, 500);                                           \
            return;                                                         \
        }                                                                   \
                                                                            \
        char audit_id[37] = {0};                                            \
        bool ok = webc_uuid(audit_id)                                       \
               && create_##singular(db, audit_id, values, field_count);     \
        /* Copy + judge the driver message BEFORE the rollback -- a         \
         * successful rollback resets sqlite/mysql last-error state. */     \
        const char *dbmsg = NULL;                                           \
        if (!ok) {                                                          \
            dbmsg = temp_sprintf("%s", db_errmsg(db));                      \
        }                                                                   \
        bool dup = db_msg_is_unique(dbmsg);                                 \
        /* System blame protocol: audit the insert inside the same txn. */  \
        const char *audit_tbl = audit_table_for_plural(#plural);            \
        char *audit_new = NULL;                                             \
        if (ok) {                                                           \
            if (audit_id[0] != '\0') {                                      \
                audit_new = audit_snapshot(db, audit_tbl, audit_id);        \
            }                                                               \
            ok = audit_log(db, sc, audit_tbl, audit_id,                     \
                           "INSERT", NULL, audit_new, NULL);                \
        }                                                                   \
        if (ok) { sql_txn_commit(db); }                                     \
        else    { sql_txn_rollback(db); }                                   \
        db_release(db);                                                       \
                                                                            \
        if (!ok) {                                                          \
            /* A duplicate unique value (code, sku, pair ...) is a user     \
             * mistake, not a crash: 409 + plain reason, which the JS       \
             * banner shows instead of "HTTP 500". */                       \
            if (dup) {                                                      \
                http_render_response(sc, 409, "text/plain", sv_from_cstr(   \
                    temp_sprintf(                                           \
                    "A %s with the same unique value already exists. (%s)", \
                    #singular, dbmsg)));                                    \
                return;                                                     \
            }                                                               \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        http_render_redirect(sc, 302,                                       \
                             http_redirect_target(sc, "/" #plural));        \
    }

#define SERVE_UPDATE(plural, singular, fields)                              \
    void serve_##plural##_update(Serve_Context *sc) {                       \
        Route_Id id = sc->route_id;   /* parsed once at the route gate */   \
        if (id.kind == ID_NONE) {                                           \
            serve_error(sc, 404);                                           \
            return;                                                         \
        }                                                                   \
                                                                            \
        size_t field_count = (fields).count;                                \
        Nob_String_View values[field_count];                                \
        char time_buf_[field_count][6];                                     \
        Nob_String_View body_sv = sb_to_sv(sc->body);                       \
                                                                            \
        SERVE_EXTRACT_FIELDS(sc, body_sv, values, fields);                  \
        bool has_nonempty_ = false;                                         \
        for (size_t k_ = 0; k_ < field_count; ++k_) {                       \
            unsigned fl_ = (fields).items[k_].flags;                        \
            if (values[k_].count != 0 && (fl_ & FLD_DATE)                   \
                && !sql_valid_date(values[k_])) {                           \
                serve_error(sc, 400);                                       \
                return;                                                     \
            }                                                               \
            if (values[k_].count != 0 && (fl_ & FLD_TIME)) {                \
                if (!sql_canonical_time(values[k_], time_buf_[k_])) {       \
                    serve_error(sc, 400);                                   \
                    return;                                                 \
                }                                                           \
                values[k_] = nob_sv_from_cstr(time_buf_[k_]);               \
            }                                                               \
            if (fl_ & FLD_NONEMPTY) {                                       \
                has_nonempty_ = true;                                       \
                if (values[k_].count == 0) {                                \
                    serve_error(sc, 400);                                   \
                    return;                                                 \
                }                                                           \
            }                                                               \
            if (values[k_].count != 0 && (fields).items[k_].name != NULL   \
                && strcmp((fields).items[k_].name, "village_id") == 0       \
                && !geo_village_valid(values[k_])) {                        \
                serve_error(sc, 400);                                       \
                return;                                                     \
            }                                                               \
        }                                                                   \
        if (!has_nonempty_) {                                               \
            for (size_t k_ = 0; k_ < field_count; ++k_) {                   \
                if ((fields).items[k_].flags & FLD_OPT) continue;           \
                if (values[k_].count == 0) {                                \
                    serve_error(sc, 400);                                   \
                    return;                                                 \
                }                                                           \
                break;                                                      \
            }                                                               \
        }                                                                   \
        db_t *db = db_acquire(DB_PRIMARY);                                          \
        if (!db) { serve_error(sc, 500); return; }                          \
        if (!sql_txn_begin(db)) {                                           \
            db_release(db);                                                   \
            serve_error(sc, 500);                                           \
            return;                                                         \
        }                                                                   \
        const char *audit_tbl = audit_table_for_plural(#plural);            \
        char *audit_old = audit_snapshot(db, audit_tbl, temp_sprintf(       \
            "%.*s", (int) id.raw.count, id.raw.data));                      \
        bool ok = update_##singular(db, values, field_count, id.raw);       \
        /* Same contract as SERVE_CREATE: judge the message before the      \
         * rollback wipes the driver's last-error state. */                 \
        const char *dbmsg = NULL;                                           \
        if (!ok) {                                                          \
            dbmsg = temp_sprintf("%s", db_errmsg(db));                      \
        }                                                                   \
        bool dup = db_msg_is_unique(dbmsg);                                 \
        char *audit_new = NULL;                                             \
        if (ok) {                                                           \
            audit_new = audit_snapshot(db, audit_tbl, temp_sprintf(         \
                "%.*s", (int) id.raw.count, id.raw.data));                  \
            ok = audit_log(db, sc, audit_tbl, temp_sprintf("%.*s",          \
                               (int) id.raw.count, id.raw.data),            \
                           "UPDATE", audit_old, audit_new, NULL);           \
        }                                                                   \
        if (ok) { sql_txn_commit(db); }                                     \
        else    { sql_txn_rollback(db); }                                   \
        db_release(db);                                                       \
        if (!ok) {                                                          \
            if (dup) {                                                      \
                http_render_response(sc, 409, "text/plain", sv_from_cstr(   \
                    temp_sprintf(                                           \
                    "A %s with the same unique value already exists. (%s)", \
                    #singular, dbmsg)));                                    \
                return;                                                     \
            }                                                               \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        http_render_redirect(sc, 302,                                       \
                             http_redirect_target(sc, "/" #plural));        \
    }

#define SERVE_EDIT(plural, singular, Plural_Type, Singular_Type)        \
    void serve_##plural##_edit(Serve_Context *sc) {                     \
        (void)sizeof(Plural_Type);                                      \
        Route_Id id = sc->route_id;                                     \
        if (id.kind == ID_NONE) {                                       \
            serve_error(sc, 404);                                       \
            return;                                                     \
        }                                                               \
        Singular_Type target = {0};                                     \
        bool found = false;                                             \
        db_t *db = db_acquire(DB_PRIMARY);                                      \
        if (!db) { serve_error(sc, 500); return; }                      \
        bool ok = read_##singular##_by_id(db, id.raw, &target, &found); \
        db_release(db);                                                   \
        if (!ok) {                                                      \
            serve_error(sc, 500);                                       \
            return;                                                     \
        }                                                               \
        if (!found) {                                                   \
            serve_error(sc, 404);                                       \
            return;                                                     \
        }                                                               \
        sc->body.count = 0;                                             \
        render_##plural##_edit_page(sc, target);                        \
        http_render_response(sc, 200, "text/html", sb_to_sv(sc->body)); \
    }

#define SERVE_DELETE(plural, singular)                                    \
    void serve_##plural##_delete(Serve_Context *sc) {                     \
        Route_Id id = sc->route_id;   /* parsed once at the route gate */ \
        if (id.kind == ID_NONE) {                                         \
            serve_error(sc, 404);                                         \
            return;                                                       \
        }                                                                 \
        db_t *db = db_acquire(DB_PRIMARY);                                        \
        if (!db) { serve_error(sc, 500); return; }                        \
        if (!sql_txn_begin(db)) {                                         \
            db_release(db);                                                 \
            serve_error(sc, 500);                                         \
            return;                                                       \
        }                                                                 \
        const char *audit_tbl = audit_table_for_plural(#plural);          \
        char *audit_old = audit_snapshot(db, audit_tbl, temp_sprintf(     \
            "%.*s", (int) id.raw.count, id.raw.data));                    \
        bool ok = delete_##singular(db, id.raw);                          \
        if (ok) {                                                         \
            ok = audit_log(db, sc, audit_tbl, temp_sprintf("%.*s",        \
                               (int) id.raw.count, id.raw.data),          \
                           "DELETE", audit_old, NULL, NULL);              \
        }                                                                 \
        if (ok) { sql_txn_commit(db); }                                   \
        else    { sql_txn_rollback(db); }                                 \
        db_release(db);                                                     \
        if (!ok) { serve_error(sc, 500); return; }                        \
        http_render_redirect(sc, 302,                                     \
                             http_redirect_target(sc, "/" #plural));      \
    }

// Soft-delete pair for tables carrying deleted_at: /{id}/delete stamps the
// column (the live list filters it out; migration cascade triggers fire),
// /{id}/restore clears it. The module provides the SQL as
// soft_delete_<singular>() / restore_<singular>() -- same shape as
// SERVE_DELETE, only the called statement differs.
#define SERVE_SOFT_DELETE(plural, singular)                                \
    void serve_##plural##_soft_delete(Serve_Context *sc) {                 \
        Route_Id id = sc->route_id;   /* parsed once at the route gate */  \
        if (id.kind == ID_NONE) {                                          \
            serve_error(sc, 404);                                          \
            return;                                                        \
        }                                                                  \
        db_t *db = db_acquire(DB_PRIMARY);                                 \
        if (!db) { serve_error(sc, 500); return; }                         \
        if (!sql_txn_begin(db)) {                                          \
            db_release(db);                                                \
            serve_error(sc, 500);                                          \
            return;                                                        \
        }                                                                  \
        const char *audit_tbl = audit_table_for_plural(#plural);           \
        char *audit_old = audit_snapshot(db, audit_tbl, temp_sprintf(      \
            "%.*s", (int) id.raw.count, id.raw.data));                     \
        bool ok = soft_delete_##singular(db, id.raw);                      \
        if (ok) {                                                          \
            ok = md_soft_delete_cascade(db, audit_tbl, id.raw);            \
        }                                                                  \
        char *audit_new = ok ? audit_snapshot(db, audit_tbl, temp_sprintf( \
            "%.*s", (int) id.raw.count, id.raw.data)) : NULL;              \
        if (ok) {                                                          \
            ok = audit_log(db, sc, audit_tbl, temp_sprintf("%.*s",         \
                               (int) id.raw.count, id.raw.data),           \
                           "SOFT_DELETE", audit_old, audit_new, NULL);     \
        }                                                                  \
        if (ok) { sql_txn_commit(db); }                                    \
        else    { sql_txn_rollback(db); }                                  \
        db_release(db);                                                    \
        if (!ok) { serve_error(sc, 500); return; }                         \
        http_render_redirect(sc, 302,                                      \
                             http_redirect_target(sc, "/" #plural));       \
    }                                                                      \
    void serve_##plural##_restore(Serve_Context *sc) {                     \
        Route_Id id = sc->route_id;                                        \
        if (id.kind == ID_NONE) {                                          \
            serve_error(sc, 404);                                          \
            return;                                                        \
        }                                                                  \
        db_t *db = db_acquire(DB_PRIMARY);                                 \
        if (!db) { serve_error(sc, 500); return; }                         \
        if (!sql_txn_begin(db)) {                                          \
            db_release(db);                                                \
            serve_error(sc, 500);                                          \
            return;                                                        \
        }                                                                  \
        const char *audit_tbl = audit_table_for_plural(#plural);           \
        char *audit_old = audit_snapshot(db, audit_tbl, temp_sprintf(      \
            "%.*s", (int) id.raw.count, id.raw.data));                     \
        /* Cascade first: the parent still carries the stamp the kids      \
           inherited (trg_restore_* matched OLD.deleted_at). */            \
        bool ok = md_restore_cascade(db, audit_tbl, id.raw);               \
        if (ok) {                                                          \
            ok = restore_##singular(db, id.raw);                           \
        }                                                                  \
        char *audit_new = ok ? audit_snapshot(db, audit_tbl, temp_sprintf( \
            "%.*s", (int) id.raw.count, id.raw.data)) : NULL;              \
        if (ok) {                                                          \
            ok = audit_log(db, sc, audit_tbl, temp_sprintf("%.*s",         \
                               (int) id.raw.count, id.raw.data),           \
                           "RESTORE", audit_old, audit_new, NULL);         \
        }                                                                  \
        if (ok) { sql_txn_commit(db); }                                    \
        else    { sql_txn_rollback(db); }                                  \
        db_release(db);                                                    \
        if (!ok) { serve_error(sc, 500); return; }                         \
        http_render_redirect(sc, 302,                                      \
                             http_redirect_target(sc, "/" #plural));       \
    }


#define SERVE_GEO_CREATE(plural, singular, fields)                          \
    void serve_##plural##_create(Serve_Context *sc) {                       \
        size_t field_count = (fields).count;                                \
        Nob_String_View values[field_count];                                \
        char time_buf_[field_count][6];                                     \
        Nob_String_View body_sv = sb_to_sv(sc->body);                       \
        SERVE_EXTRACT_FIELDS(sc, body_sv, values, fields);                  \
        bool has_nonempty_ = false;                                         \
        for (size_t k_ = 0; k_ < field_count; ++k_) {                       \
            unsigned fl_ = (fields).items[k_].flags;                        \
            if (values[k_].count != 0 && (fl_ & FLD_DATE)                   \
                && !sql_valid_date(values[k_])) {                           \
                serve_error(sc, 400); return;                               \
            }                                                               \
            if (values[k_].count != 0 && (fl_ & FLD_TIME)) {                \
                if (!sql_canonical_time(values[k_], time_buf_[k_])) {       \
                    serve_error(sc, 400); return;                           \
                }                                                           \
                values[k_] = nob_sv_from_cstr(time_buf_[k_]);               \
            }                                                               \
            if (fl_ & FLD_NONEMPTY) {                                       \
                has_nonempty_ = true;                                       \
                if (values[k_].count == 0) { serve_error(sc, 400); return; }\
            }                                                               \
        }                                                                   \
        if (!has_nonempty_) {                                               \
            for (size_t k_ = 0; k_ < field_count; ++k_) {                   \
                if ((fields).items[k_].flags & FLD_OPT) continue;           \
                if (values[k_].count == 0) { serve_error(sc, 400); return; }\
                break;                                                      \
            }                                                               \
        }                                                                   \
        db_t *gdb = db_acquire_mode(DB_GEO, DB_ACCESS_RW);                                          \
        db_t *pdb = db_acquire(DB_PRIMARY);                                         \
        if (!gdb || !pdb) {                                                 \
            if (gdb) db_release(gdb);                                     \
            if (pdb) db_release(pdb);                                         \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        if (!sql_txn_begin(gdb)) {                                          \
            db_release(gdb); db_release(pdb);                               \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        char audit_id[37] = {0};                                            \
        bool ok = webc_uuid(audit_id)                                       \
               && create_##singular(gdb, audit_id, values, field_count);    \
        const char *dbmsg = NULL;                                           \
        if (!ok) dbmsg = temp_sprintf("%s", db_errmsg(gdb));                \
        bool dup = db_msg_is_unique(dbmsg);                                 \
        const char *audit_tbl = audit_table_for_plural(#plural);            \
        char *audit_new = NULL;                                             \
        if (ok && audit_id[0] != '\0') {                                    \
            audit_new = audit_snapshot(gdb, audit_tbl, audit_id);           \
        }                                                                   \
        if (ok) ok = sql_txn_commit(gdb);                                   \
        else sql_txn_rollback(gdb);                                         \
        if (ok) {                                                           \
            if (!sql_txn_begin(pdb)) ok = false;                            \
            else {                                                          \
                ok = audit_log(pdb, sc, audit_tbl, audit_id,                \
                               "INSERT", NULL, audit_new, NULL);            \
                if (ok) ok = sql_txn_commit(pdb);                           \
                else sql_txn_rollback(pdb);                                 \
            }                                                               \
        }                                                                   \
        db_release(gdb); db_release(pdb);                                   \
        if (!ok) {                                                          \
            if (dup) {                                                      \
                http_render_response(sc, 409, "text/plain", sv_from_cstr(\
                    temp_sprintf("A %s with the same unique value already " \
                                 "exists. (%s)", #singular, dbmsg)));       \
                return;                                                     \
            }                                                               \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        http_render_redirect(sc, 302,                                       \
                             http_redirect_target(sc, "/" #plural));        \
    }

#define SERVE_GEO_UPDATE(plural, singular, fields)                          \
    void serve_##plural##_update(Serve_Context *sc) {                       \
        Route_Id id = sc->route_id;                                         \
        if (id.kind == ID_NONE) { serve_error(sc, 404); return; }           \
        size_t field_count = (fields).count;                                \
        Nob_String_View values[field_count];                                \
        char time_buf_[field_count][6];                                     \
        Nob_String_View body_sv = sb_to_sv(sc->body);                       \
        SERVE_EXTRACT_FIELDS(sc, body_sv, values, fields);                  \
        bool has_nonempty_ = false;                                         \
        for (size_t k_ = 0; k_ < field_count; ++k_) {                       \
            unsigned fl_ = (fields).items[k_].flags;                        \
            if (values[k_].count != 0 && (fl_ & FLD_DATE)                   \
                && !sql_valid_date(values[k_])) {                           \
                serve_error(sc, 400); return;                               \
            }                                                               \
            if (values[k_].count != 0 && (fl_ & FLD_TIME)) {                \
                if (!sql_canonical_time(values[k_], time_buf_[k_])) {       \
                    serve_error(sc, 400); return;                           \
                }                                                           \
                values[k_] = nob_sv_from_cstr(time_buf_[k_]);               \
            }                                                               \
            if (fl_ & FLD_NONEMPTY) {                                       \
                has_nonempty_ = true;                                       \
                if (values[k_].count == 0) { serve_error(sc, 400); return; }\
            }                                                               \
        }                                                                   \
        if (!has_nonempty_) {                                               \
            for (size_t k_ = 0; k_ < field_count; ++k_) {                   \
                if ((fields).items[k_].flags & FLD_OPT) continue;           \
                if (values[k_].count == 0) { serve_error(sc, 400); return; }\
                break;                                                      \
            }                                                               \
        }                                                                   \
        db_t *gdb = db_acquire_mode(DB_GEO, DB_ACCESS_RW);                                          \
        db_t *pdb = db_acquire(DB_PRIMARY);                                         \
        if (!gdb || !pdb) {                                                 \
            if (gdb) db_release(gdb);                                     \
            if (pdb) db_release(pdb);                                         \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        if (!sql_txn_begin(gdb)) {                                          \
            db_release(gdb); \
            db_release(pdb);                               \
            serve_error(sc, 500); \
            return;                                   \
        }                                                                   \
        const char *audit_tbl = audit_table_for_plural(#plural);            \
        char *audit_old = audit_snapshot(gdb, audit_tbl, temp_sprintf(      \
            "%.*s", (int) id.raw.count, id.raw.data));                      \
        bool ok = update_##singular(gdb, values, field_count, id.raw);      \
        const char *dbmsg = NULL;                                           \
        if (!ok) dbmsg = temp_sprintf("%s", db_errmsg(gdb));                \
        bool dup = db_msg_is_unique(dbmsg);                                 \
        char *audit_new = NULL;                                             \
        if (ok) audit_new = audit_snapshot(gdb, audit_tbl, temp_sprintf(    \
            "%.*s", (int) id.raw.count, id.raw.data));                      \
        if (ok) ok = sql_txn_commit(gdb);                                   \
        else sql_txn_rollback(gdb);                                         \
        if (ok) {                                                           \
            if (!sql_txn_begin(pdb)) ok = false;                            \
            else {                                                          \
                ok = audit_log(pdb, sc, audit_tbl, temp_sprintf("%.*s",     \
                                   (int) id.raw.count, id.raw.data),        \
                               "UPDATE", audit_old, audit_new, NULL);       \
                if (ok) ok = sql_txn_commit(pdb);                           \
                else sql_txn_rollback(pdb);                                 \
            }                                                               \
        }                                                                   \
        db_release(gdb); \
        db_release(pdb);                                   \
        if (!ok) {                                                          \
            if (dup) {                                                      \
                http_render_response(sc, 409, "text/plain", sv_from_cstr(   \
                    temp_sprintf("A %s with the same unique value already " \
                                 "exists. (%s)", #singular, dbmsg)));       \
                return;                                                     \
            }                                                               \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        http_render_redirect(sc, 302,                                       \
                             http_redirect_target(sc, "/" #plural));        \
    }

#define SERVE_GEO_SOFT_DELETE(plural, singular)                             \
    void serve_##plural##_soft_delete(Serve_Context *sc) {                  \
        Route_Id id = sc->route_id;                                         \
        if (id.kind == ID_NONE) { serve_error(sc, 404); return; }           \
        db_t *gdb = db_acquire_mode(DB_GEO, DB_ACCESS_RW);                                          \
        db_t *pdb = db_acquire(DB_PRIMARY);                                         \
        if (!gdb || !pdb) {                                                 \
            if (gdb) db_release(gdb);                                     \
            if (pdb) db_release(pdb);                                         \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        if (!sql_txn_begin(gdb)) {                                          \
            db_release(gdb); db_release(pdb);                               \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        const char *audit_tbl = audit_table_for_plural(#plural);            \
        char *audit_old = audit_snapshot(gdb, audit_tbl, temp_sprintf(      \
            "%.*s", (int) id.raw.count, id.raw.data));                      \
        bool ok = soft_delete_##singular(gdb, id.raw);                      \
        if (ok) ok = md_soft_delete_cascade(gdb, audit_tbl, id.raw);        \
        char *audit_new = ok ? audit_snapshot(gdb, audit_tbl, temp_sprintf( \
            "%.*s", (int) id.raw.count, id.raw.data)) : NULL;               \
        if (ok) ok = sql_txn_commit(gdb);                                   \
        else sql_txn_rollback(gdb);                                         \
        if (ok) {                                                           \
            if (!sql_txn_begin(pdb)) ok = false;                            \
            else {                                                          \
                ok = audit_log(pdb, sc, audit_tbl, temp_sprintf("%.*s",     \
                                   (int) id.raw.count, id.raw.data),        \
                               "SOFT_DELETE", audit_old, audit_new, NULL);  \
                if (ok) ok = sql_txn_commit(pdb);                           \
                else sql_txn_rollback(pdb);                                 \
            }                                                               \
        }                                                                   \
        db_release(gdb); db_release(pdb);                                   \
        if (!ok) { serve_error(sc, 500); return; }                          \
        http_render_redirect(sc, 302,                                       \
                             http_redirect_target(sc, "/" #plural));        \
    }                                                                       \
    void serve_##plural##_restore(Serve_Context *sc) {                      \
        Route_Id id = sc->route_id;                                         \
        if (id.kind == ID_NONE) { serve_error(sc, 404); return; }           \
        db_t *gdb = db_acquire_mode(DB_GEO, DB_ACCESS_RW);                                          \
        db_t *pdb = db_acquire(DB_PRIMARY);                                         \
        if (!gdb || !pdb) {                                                 \
            if (gdb) db_release(gdb);                                     \
            if (pdb) db_release(pdb);                                         \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        if (!sql_txn_begin(gdb)) {                                          \
            db_release(gdb); db_release(pdb);                               \
            serve_error(sc, 500); return;                                   \
        }                                                                   \
        const char *audit_tbl = audit_table_for_plural(#plural);            \
        char *audit_old = audit_snapshot(gdb, audit_tbl, temp_sprintf(      \
            "%.*s", (int) id.raw.count, id.raw.data));                      \
        bool ok = md_restore_cascade(gdb, audit_tbl, id.raw);               \
        if (ok) ok = restore_##singular(gdb, id.raw);                       \
        char *audit_new = ok ? audit_snapshot(gdb, audit_tbl, temp_sprintf( \
            "%.*s", (int) id.raw.count, id.raw.data)) : NULL;               \
        if (ok) ok = sql_txn_commit(gdb);                                   \
        else sql_txn_rollback(gdb);                                         \
        if (ok) {                                                           \
            if (!sql_txn_begin(pdb)) ok = false;                            \
            else {                                                          \
                ok = audit_log(pdb, sc, audit_tbl, temp_sprintf("%.*s",     \
                                   (int) id.raw.count, id.raw.data),        \
                               "RESTORE", audit_old, audit_new, NULL);      \
                if (ok) ok = sql_txn_commit(pdb);                           \
                else sql_txn_rollback(pdb);                                 \
            }                                                               \
        }                                                                   \
        db_release(gdb); db_release(pdb);                                   \
        if (!ok) { serve_error(sc, 500); return; }                          \
        http_render_redirect(sc, 302,                                       \
                             http_redirect_target(sc, "/" #plural));        \
    }

#define SERVE_CRUD(plural,      singular,                    \
                   Plural_Type, Singular_Type,               \
                   fields)                                   \
    SERVE_READ(plural, Plural_Type)                          \
    SERVE_CREATE(plural, singular, fields)                   \
    SERVE_UPDATE(plural, singular, fields)                   \
    SERVE_EDIT(plural, singular, Plural_Type, Singular_Type) \
    SERVE_SOFT_DELETE(plural, singular)                      \
    SERVE_DELETE(plural, singular)


#endif // !WEBC_TEMPLATE_H

