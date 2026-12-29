#include "i18n.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/db/seed.h"
#include "src/http/utils.h"

static const char *POS_I18N_TOOLBAR =
	"<div class=\"mb-3 flex flex-wrap items-center gap-2 text-sm\">"
	    "<a href=\"/pos/i18n/keys\" "
	    "class=\"px-2 py-1.5 font-medium cat:bg-blue cat:text-gray-50 hover:brightness-90\">"
	    "All Translation Keys</a>"
	"</div>";

enum {
    LNG_CODE, LNG_NAME, LNG_IS_DEFAULT, LNG_IS_ACTIVE,
};

static const Sql_Fields lng_fields = SQL_FIELDS_INIT(
    [LNG_CODE]       = { "code",       SQLF_TEXT },
    [LNG_NAME]       = { "name",       SQLF_TEXT },
    [LNG_IS_DEFAULT] = { "is_default", FLD_OPT|SQLF_INT0 },
    [LNG_IS_ACTIVE]  = { "is_active",  FLD_OPT|SQLF_INT0 },
);

// =========================================================================
// /pos/i18n: code + name + is_default/is_active (0/1 numerics; empty
// input -> 0 via sql_int_if_empty). created_at rides its column default (not a
// form key). Child: translations (fk language_id via query).
// =========================================================================

MD_Columns md_languages_columns = MD_COLS_INIT(
    { .name = "code", .label = "Code", .flags = COL_TYPE_TEXT },
    { .name = "name", .label = "Name", .flags = COL_TYPE_TEXT },
    { .name = "is_default", .label = "Default", .flags = COL_TYPE_NUM },
    { .name = "is_active", .label = "Active", .flags = COL_TYPE_NUM },
);
// Child shape: key/value pairs under a
static MD_Columns md_translation_columns = MD_COLS_INIT(
    { .name = "trans_key", .label = "Key", .flags = COL_TYPE_TEXT },
    { .name = "trans_value", .label = "Value", .flags = COL_TYPE_TEXT },
);
// DB mutations only -- list loading lives in the master_child engine.
static bool create_language(db_t *db, const char *id,
                            String_View *values, size_t count)
{
    if (count < lng_fields.count) return false;
    static const char q[] =
        "INSERT INTO languages (id, code, name, is_default, is_active) "
        "VALUES (?, ?, ?, ?, ?);";
    return sql_exec(db, q, SQL_SV(sv_from_cstr(id)),
        sql_field_val(&lng_fields.items[LNG_CODE], values[0]),
        sql_field_val(&lng_fields.items[LNG_NAME], values[1]),
        sql_field_val(&lng_fields.items[LNG_IS_DEFAULT], values[2]),
        sql_field_val(&lng_fields.items[LNG_IS_ACTIVE], values[3]));
}

static bool update_language(db_t *db, String_View *values, size_t count,
							String_View id)
{
	if (count < lng_fields.count) {
		return false;
	}
	static const char q[] =
		"UPDATE languages SET "
		"code = COALESCE(NULLIF(?, ''), code), "
		"name = COALESCE(NULLIF(?, ''), name), "
		"is_default = COALESCE(?, is_default), "
		"is_active = COALESCE(?, is_active), "
		"updated_at = @NOW_UTC "
		"WHERE id = ?;";
	return sql_exec(db, q,
					SQL_SV(values[0]),
					SQL_SV(values[1]),
					sql_null_or_int(values[LNG_IS_DEFAULT]),
					sql_null_or_int(values[LNG_IS_ACTIVE]),
					SQL_SV(id));
}

static bool soft_delete_language(db_t *db, String_View id) {
	static const char q[] =
		"UPDATE languages SET deleted_at = @NOW_UTC, updated_at = @NOW_UTC "
		"WHERE id = ?;";
	return sql_exec(db, q, SQL_SV(id));
}

static bool restore_language(db_t *db, String_View id) {
	static const char q[] =
		"UPDATE languages SET deleted_at = NULL, updated_at = @NOW_UTC "
		"WHERE id = ?;";
	return sql_exec(db, q, SQL_SV(id));
}

void serve_pos_i18n(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "translations",
            .title        = "Strings",
            .fk_column    = "language_id",
            .id_column    = "id",
            .crud_path    = "/pos/translations",
            .cols         = md_translation_columns,
            .soft_delete  = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "languages",
        .title          = "Languages",
        .id_column      = "id",
        .crud_path      = "/pos/i18n",
        .cols           = md_languages_columns,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
        .toolbar_html   = POS_I18N_TOOLBAR,
    };
    serve_master_child(sc, &config);
}

static bool lang_txn_finish(db_t *db, bool ok) {
	if (ok) {
		ok = sql_txn_commit(db);
	} else {
		sql_txn_rollback(db);
	}
	db_release(db);
	if (ok) {
		i18n_dev_export_if_enabled();
	}
	return ok;
}

void serve_pos_i18n_create(Serve_Context *sc) {
	size_t field_count = lng_fields.count;
	Nob_String_View values[field_count];
	Nob_String_View body_sv = sb_to_sv(sc->body);
	SERVE_EXTRACT_FIELDS(sc, body_sv, values, lng_fields);
	db_t *db = db_acquire(DB_PRIMARY);
	if (db == NULL) {
		serve_error(sc, 500);
		return;
	}
	if (!sql_txn_begin(db)) {
		db_release(db);
		serve_error(sc, 500);
		return;
	}
	char audit_id[37] = {0};
	bool ok = webc_uuid(audit_id)
		&& create_language(db, audit_id, values, field_count);
	const char *dbmsg = NULL;
	if (!ok) {
		dbmsg = temp_sprintf("%s", db_errmsg(db));
	}
	bool dup = db_msg_is_unique(dbmsg);
	if (ok) {
		char *audit_new = audit_snapshot(db, "languages", audit_id);
		ok = audit_log(db, sc, "languages", audit_id,
					   "INSERT", NULL, audit_new, NULL);
	}
	ok = lang_txn_finish(db, ok);
	if (!ok) {
		if (dup) {
			http_render_response(sc, 409, "text/plain",
								 sv_from_cstr("Language code already exists."));
			return;
		}
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}

void serve_pos_i18n_update(Serve_Context *sc) {
	Route_Id id = sc->route_id;
	if (id.kind == ID_NONE) {
		serve_error(sc, 404);
		return;
	}
	size_t field_count = lng_fields.count;
	Nob_String_View values[field_count];
	Nob_String_View body_sv = sb_to_sv(sc->body);
	SERVE_EXTRACT_FIELDS(sc, body_sv, values, lng_fields);
	db_t *db = db_acquire(DB_PRIMARY);
	if (db == NULL) {
		serve_error(sc, 500);
		return;
	}
	if (!sql_txn_begin(db)) {
		db_release(db);
		serve_error(sc, 500);
		return;
	}
	const char *id_s = temp_sprintf("%.*s", (int)id.raw.count, id.raw.data);
	char *audit_old = audit_snapshot(db, "languages", id_s);
	bool ok = update_language(db, values, field_count, id.raw);
	const char *dbmsg = NULL;
	if (!ok) {
		dbmsg = temp_sprintf("%s", db_errmsg(db));
	}
	bool dup = db_msg_is_unique(dbmsg);
	if (ok) {
		char *audit_new = audit_snapshot(db, "languages", id_s);
		ok = audit_log(db, sc, "languages", id_s,
					   "UPDATE", audit_old, audit_new, NULL);
	}
	ok = lang_txn_finish(db, ok);
	if (!ok) {
		if (dup) {
			http_render_response(sc, 409, "text/plain",
								 sv_from_cstr("Language code already exists."));
			return;
		}
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}

void serve_pos_i18n_soft_delete(Serve_Context *sc) {
	Route_Id id = sc->route_id;
	if (id.kind == ID_NONE) {
		serve_error(sc, 404);
		return;
	}
	db_t *db = db_acquire(DB_PRIMARY);
	if (db == NULL) {
		serve_error(sc, 500);
		return;
	}
	if (!sql_txn_begin(db)) {
		db_release(db);
		serve_error(sc, 500);
		return;
	}
	const char *id_s = temp_sprintf("%.*s", (int)id.raw.count, id.raw.data);
	char *audit_old = audit_snapshot(db, "languages", id_s);
	bool ok = soft_delete_language(db, id.raw);
	if (ok) {
		ok = md_soft_delete_cascade(db, "languages", id.raw);
	}
	if (ok) {
		char *audit_new = audit_snapshot(db, "languages", id_s);
		ok = audit_log(db, sc, "languages", id_s,
					   "SOFT_DELETE", audit_old, audit_new, NULL);
	}
	if (!lang_txn_finish(db, ok)) {
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}

void serve_pos_i18n_restore(Serve_Context *sc) {
	Route_Id id = sc->route_id;
	if (id.kind == ID_NONE) {
		serve_error(sc, 404);
		return;
	}
	db_t *db = db_acquire(DB_PRIMARY);
	if (db == NULL) {
		serve_error(sc, 500);
		return;
	}
	if (!sql_txn_begin(db)) {
		db_release(db);
		serve_error(sc, 500);
		return;
	}
	const char *id_s = temp_sprintf("%.*s", (int)id.raw.count, id.raw.data);
	char *audit_old = audit_snapshot(db, "languages", id_s);
	bool ok = md_restore_cascade(db, "languages", id.raw);
	if (ok) {
		ok = restore_language(db, id.raw);
	}
	if (ok) {
		char *audit_new = audit_snapshot(db, "languages", id_s);
		ok = audit_log(db, sc, "languages", id_s,
					   "RESTORE", audit_old, audit_new, NULL);
	}
	if (!lang_txn_finish(db, ok)) {
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}
