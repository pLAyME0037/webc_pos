#include "translations.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/db/seed.h"
#include "src/http/utils.h"
#include "src/layout/header.h"
#include "src/layout/footer.h"

enum {
    TRN_TRANS_KEY, TRN_TRANS_VALUE, TRN_LANGUAGE_ID
};

static const Sql_Fields trn_fields = SQL_FIELDS_INIT(
    [TRN_TRANS_KEY]   = { "trans_key", SQLF_TEXT },
    [TRN_TRANS_VALUE] = { "trans_value", SQLF_TEXT },
    [TRN_LANGUAGE_ID] = { "language_id", FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// translations rows: created/edited from the /pos/i18n Strings child tab
// (language_id rides the form's query string). UNIQUE(language_id,
// trans_key) -- a duplicate key fails loudly (500). The language never
// moves (child fk, query echo on update).
// =========================================================================

static bool create_translation(db_t *db, const char *id,
                               String_View *values, size_t count)
{
    if (count < trn_fields.count) return false;
    static const char q[] =
        "INSERT INTO translations (id, language_id, trans_key, trans_value) "
        "VALUES (?, ?, ?, ?);";
    return sql_exec(db, q, SQL_SV(sv_from_cstr(id)),
        sql_field_val(&trn_fields.items[TRN_LANGUAGE_ID], values[2]),
        sql_field_val(&trn_fields.items[TRN_TRANS_KEY],   values[0]),
        sql_field_val(&trn_fields.items[TRN_TRANS_VALUE], values[1]));
}

static bool update_translation(db_t *db, String_View *values, size_t count,
                               String_View id)
{
    if (count < trn_fields.count) return false;
    static const char q[] = "UPDATE translations SET "
                         "trans_key = COALESCE(NULLIF(?, ''), trans_key), "
                         "trans_value = COALESCE(NULLIF(?, ''), trans_value), "
                         "updated_at = @NOW_UTC "
                         "WHERE id = ?;";
    return sql_exec(db, q, SQL_SV(values[0]), SQL_SV(values[1]), SQL_SV(id));
}

static bool soft_delete_translation(db_t *db, String_View id) {
    static const char q[] = "UPDATE translations SET "
                         "updated_at = @NOW_UTC, "
                         "deleted_at = @NOW_UTC "
                         "WHERE id = ?;";
    return sql_exec(db, q, SQL_SV(id));
}

static bool restore_translation(db_t *db, String_View id) {
    static const char q[] = "UPDATE translations SET "
                            "updated_at = @NOW_UTC, "
                            "deleted_at = NULL "
                            "WHERE id = ?;";
    return sql_exec(db, q, SQL_SV(id));
}

static bool i18n_txn_finish(db_t *db, bool ok) {
    if (ok) ok = sql_txn_commit(db);
    else sql_txn_rollback(db);
    db_release(db);
    if (ok) i18n_dev_export_if_enabled();
    return ok;
}

void serve_pos_translations_create(Serve_Context *sc) {
	size_t field_count = trn_fields.count;
	Nob_String_View values[field_count];
	Nob_String_View body_sv = sb_to_sv(sc->body);
	SERVE_EXTRACT_FIELDS(sc, body_sv, values, trn_fields);
	if (values[TRN_TRANS_KEY].count == 0) {
		serve_error(sc, 400);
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
	char audit_id[37] = {0};
	bool ok = webc_uuid(audit_id)
		&& create_translation(db, audit_id, values, field_count);
	const char *dbmsg = NULL;
	if (!ok) {
		dbmsg = temp_sprintf("%s", db_errmsg(db));
	}
	bool dup = db_msg_is_unique(dbmsg);
	if (ok) {
		char *audit_new = audit_snapshot(db, "translations", audit_id);
		ok = audit_log(db, sc, "translations", audit_id,
					   "INSERT", NULL, audit_new, NULL);
	}
	ok = i18n_txn_finish(db, ok);
	if (!ok) {
		if (dup) {
			http_render_response(sc, 409, "text/plain",
								 sv_from_cstr("Translation key already exists for this language."));
			return;
		}
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}

void serve_pos_translations_update(Serve_Context *sc) {
	Route_Id id = sc->route_id;
	if (id.kind == ID_NONE) {
		serve_error(sc, 404);
		return;
	}
	size_t field_count = trn_fields.count;
	Nob_String_View values[field_count];
	Nob_String_View body_sv = sb_to_sv(sc->body);
	SERVE_EXTRACT_FIELDS(sc, body_sv, values, trn_fields);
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
	char *audit_old = audit_snapshot(db, "translations", id_s);
	bool ok = update_translation(db, values, field_count, id.raw);
	const char *dbmsg = NULL;
	if (!ok) {
		dbmsg = temp_sprintf("%s", db_errmsg(db));
	}
	bool dup = db_msg_is_unique(dbmsg);
	if (ok) {
		char *audit_new = audit_snapshot(db, "translations", id_s);
		ok = audit_log(db, sc, "translations", id_s,
					   "UPDATE", audit_old, audit_new, NULL);
	}
	ok = i18n_txn_finish(db, ok);
	if (!ok) {
		if (dup) {
			http_render_response(sc, 409, "text/plain",
								 sv_from_cstr("Translation key already exists for this language."));
			return;
		}
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}

void serve_pos_translations_soft_delete(Serve_Context *sc) {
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
	char *audit_old = audit_snapshot(db, "translations", id_s);
	bool ok = soft_delete_translation(db, id.raw);
	if (ok) {
		ok = md_soft_delete_cascade(db, "translations", id.raw);
	}
	if (ok) {
		char *audit_new = audit_snapshot(db, "translations", id_s);
		ok = audit_log(db, sc, "translations", id_s,
					   "SOFT_DELETE", audit_old, audit_new, NULL);
	}
	if (!i18n_txn_finish(db, ok)) {
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}

void serve_pos_translations_restore(Serve_Context *sc) {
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
	char *audit_old = audit_snapshot(db, "translations", id_s);
	bool ok = md_restore_cascade(db, "translations", id.raw);
	if (ok) {
		ok = restore_translation(db, id.raw);
	}
	if (ok) {
		char *audit_new = audit_snapshot(db, "translations", id_s);
		ok = audit_log(db, sc, "translations", id_s,
					   "RESTORE", audit_old, audit_new, NULL);
	}
	if (!i18n_txn_finish(db, ok)) {
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, http_redirect_target(sc, "/pos/i18n"));
}

/* ---- Grouped trans_key UI (/pos/i18n/keys) ---- */

typedef struct {
	char id[40];
	char code[16];
	char name[64];
} I18n_Key_Lang;

typedef struct {
	char *key;
	char **vals;
} I18n_Key_Row;

static bool i18n_key_valid(String_View k) {
	if (k.count == 0 || k.count > 191) {
		return false;
	}
	for (size_t i = 0; i < k.count; ++i) {
		unsigned char c = (unsigned char)k.data[i];
		bool ok = (c >= 'A' && c <= 'Z')
			   || (c >= 'a' && c <= 'z')
			   || (c >= '0' && c <= '9')
			   || c == '.' || c == '_' || c == '-';
		if (!ok) {
			return false;
		}
	}
	return true;
}

static bool i18n_key_exists_ok(String_View k) {
	if (k.count == 0 || k.count > 191) {
		return false;
	}
	for (size_t i = 0; i < k.count; ++i) {
		unsigned char c = (unsigned char)k.data[i];
		if (c < 0x20 || c == 0x7f) {
			return false;
		}
	}
	return true;
}

static const char *i18n_like_escape(String_View raw) {
	String_Builder pat = {0};
	sb_append_cstr(&pat, "%");
	for (size_t i = 0; i < raw.count; ++i) {
		char ch = raw.data[i];
		if (ch == '!' || ch == '%' || ch == '_') {
			sb_append_buf(&pat, "!", 1);
		}
		sb_append_buf(&pat, &ch, 1);
	}
	sb_append_cstr(&pat, "%");
	sb_append_null(&pat);
	const char *out = temp_strdup(pat.items);
	sb_free(pat);
	return out;
}

static bool load_active_langs(db_t *db, I18n_Key_Lang **out, size_t *out_n) {
	*out = NULL;
	*out_n = 0;
	static const char q[] =
		"SELECT id, code, name FROM languages "
		"WHERE is_active = 1 AND deleted_at IS NULL "
		"ORDER BY is_default DESC, code ASC;";
	sql_stmt st = {0};
	if (!sql_prepare(db, q, &st)) {
		return false;
	}
	I18n_Key_Lang *items = NULL;
	size_t n = 0;
	size_t cap = 0;
	Sql_Step rc = SQL_DONE;
	while ((rc = sql_step(&st)) == SQL_ROW) {
		const char *id = sql_col_text(&st, 0);
		const char *code = sql_col_text(&st, 1);
		const char *name = sql_col_text(&st, 2);
		if (id == NULL || code == NULL || code[0] == '\0') {
			continue;
		}
		if (n == cap) {
			size_t next_cap = 8;
			if (cap != 0) {
				next_cap = cap * 2;
			}
			I18n_Key_Lang *grown = realloc(items, next_cap * sizeof(*grown));
			if (grown == NULL) {
				free(items);
				sql_finalize(&st);
				return false;
			}
			items = grown;
			cap = next_cap;
		}
		snprintf(items[n].id, sizeof(items[n].id), "%s", id);
		snprintf(items[n].code, sizeof(items[n].code), "%s", code);
		if (name != NULL) {
			snprintf(items[n].name, sizeof(items[n].name), "%s", name);
		} else {
			items[n].name[0] = '\0';
		}
		++n;
	}
	sql_finalize(&st);
	if (rc != SQL_DONE) {
		free(items);
		return false;
	}
	*out = items;
	*out_n = n;
	return true;
}

static size_t count_distinct_keys(db_t *db, bool show_deleted,
								  const char *pattern) {
	const char *cast_t = "TEXT";
	if (db->drv != NULL && db->drv->meta.cast_text_type != NULL) {
		cast_t = db->drv->meta.cast_text_type;
	}
	const char *del_cond = "t.deleted_at IS NULL";
	const char *del_cond2 = "t2.deleted_at IS NULL";
	if (show_deleted) {
		del_cond = "t.deleted_at IS NOT NULL";
		del_cond2 = "t2.deleted_at IS NOT NULL";
	}
	String_Builder sql = {0};
	sb_appendf(&sql,
			   "SELECT COUNT(DISTINCT t.trans_key) "
			   "FROM translations t "
			   "JOIN languages l ON l.id = t.language_id "
			   "WHERE %s AND l.deleted_at IS NULL",
			   del_cond);
	if (pattern != NULL) {
		sb_appendf(&sql,
				   " AND (CAST(t.trans_key AS %s) LIKE ? ESCAPE '!' "
				   "OR EXISTS (SELECT 1 FROM translations t2 "
				   "WHERE t2.trans_key = t.trans_key AND %s "
				   "AND CAST(t2.trans_value AS %s) LIKE ? ESCAPE '!'))",
				   cast_t, del_cond2, cast_t);
	}
	sb_append_cstr(&sql, ";");
	sb_append_null(&sql);

	sql_stmt st = {0};
	size_t total = 0;
	bool ok = sql_prepare(db, sql.items, &st);
	if (ok && pattern != NULL) {
		ok = sql_bind(&st, 1, SQL_SV(sv_from_cstr(pattern)))
		  && sql_bind(&st, 2, SQL_SV(sv_from_cstr(pattern)));
	}
	if (ok && sql_step(&st) == SQL_ROW) {
		long long v = sql_col_int64(&st, 0);
		if (v > 0) {
			total = (size_t)v;
		}
	}
	sql_finalize(&st);
	sb_free(sql);
	return total;
}

static bool load_pivoted_keys(db_t *db, bool show_deleted,
							  const char *pattern,
							  const Page_Info *page,
							  const I18n_Key_Lang *langs, size_t nlangs,
							  I18n_Key_Row **out_rows, size_t *out_n) {
	*out_rows = NULL;
	*out_n = 0;

	const char *cast_t = "TEXT";
	if (db->drv != NULL && db->drv->meta.cast_text_type != NULL) {
		cast_t = db->drv->meta.cast_text_type;
	}
	const char *del_cond = "t.deleted_at IS NULL";
	const char *del_cond2 = "t2.deleted_at IS NULL";
	if (show_deleted) {
		del_cond = "t.deleted_at IS NOT NULL";
		del_cond2 = "t2.deleted_at IS NOT NULL";
	}
	String_Builder sql = {0};
	sb_appendf(&sql,
			   "SELECT DISTINCT t.trans_key "
			   "FROM translations t "
			   "JOIN languages l ON l.id = t.language_id "
			   "WHERE %s AND l.deleted_at IS NULL",
			   del_cond);
	if (pattern != NULL) {
		sb_appendf(&sql,
				   " AND (CAST(t.trans_key AS %s) LIKE ? ESCAPE '!' "
				   "OR EXISTS (SELECT 1 FROM translations t2 "
				   "WHERE t2.trans_key = t.trans_key AND %s "
				   "AND CAST(t2.trans_value AS %s) LIKE ? ESCAPE '!'))",
				   cast_t, del_cond2, cast_t);
	}
	sb_appendf(&sql, " ORDER BY t.trans_key ASC LIMIT %zu OFFSET %zu;",
			   page->per_page, page->offset);
	sb_append_null(&sql);

	sql_stmt st = {0};
	bool ok = sql_prepare(db, sql.items, &st);
	if (ok && pattern != NULL) {
		ok = sql_bind(&st, 1, SQL_SV(sv_from_cstr(pattern)))
		  && sql_bind(&st, 2, SQL_SV(sv_from_cstr(pattern)));
	}
	sb_free(sql);
	if (!ok) {
		sql_finalize(&st);
		return false;
	}

	I18n_Key_Row *rows = NULL;
	size_t n = 0;
	size_t cap = 0;
	Sql_Step rc = SQL_DONE;
	while ((rc = sql_step(&st)) == SQL_ROW) {
		const char *k = sql_col_text(&st, 0);
		if (k == NULL || k[0] == '\0') {
			continue;
		}
		if (n == cap) {
			size_t next_cap = 16;
			if (cap != 0) {
				next_cap = cap * 2;
			}
			I18n_Key_Row *grown = realloc(rows, next_cap * sizeof(*grown));
			if (grown == NULL) {
				ok = false;
				break;
			}
			rows = grown;
			cap = next_cap;
		}
		rows[n].key = strdup(k);
		rows[n].vals = calloc(nlangs > 0 ? nlangs : 1, sizeof(char *));
		if (rows[n].key == NULL || rows[n].vals == NULL) {
			free(rows[n].key);
			free(rows[n].vals);
			ok = false;
			break;
		}
		++n;
	}
	sql_finalize(&st);
	if (!ok || rc != SQL_DONE) {
		for (size_t i = 0; i < n; ++i) {
			free(rows[i].key);
			free(rows[i].vals);
		}
		free(rows);
		return false;
	}

	if (n > 0 && nlangs > 0) {
		String_Builder vq = {0};
		sb_appendf(&vq,
				   "SELECT t.trans_key, t.language_id, t.trans_value "
				   "FROM translations t WHERE %s AND t.trans_key IN (",
				   del_cond);
		for (size_t i = 0; i < n; ++i) {
			if (i > 0) {
				sb_append_cstr(&vq, ", ");
			}
			sb_append_cstr(&vq, "?");
		}
		sb_append_cstr(&vq, ");");
		sb_append_null(&vq);

		sql_stmt vst = {0};
		bool vok = sql_prepare(db, vq.items, &vst);
		sb_free(vq);
		for (size_t i = 0; vok && i < n; ++i) {
			vok = sql_bind(&vst, (int)(i + 1), SQL_SV(sv_from_cstr(rows[i].key)));
		}
		if (vok) {
			while (sql_step(&vst) == SQL_ROW) {
				const char *rk = sql_col_text(&vst, 0);
				const char *rl = sql_col_text(&vst, 1);
				const char *rv = sql_col_text(&vst, 2);
				if (rk == NULL || rl == NULL || rv == NULL) {
					continue;
				}
				size_t li = nlangs;
				for (size_t j = 0; j < nlangs; ++j) {
					if (strcmp(langs[j].id, rl) == 0) {
						li = j;
						break;
					}
				}
				if (li == nlangs) {
					continue;
				}
				for (size_t i = 0; i < n; ++i) {
					if (strcmp(rows[i].key, rk) == 0) {
						free(rows[i].vals[li]);
						rows[i].vals[li] = strdup(rv);
						break;
					}
				}
			}
		}
		sql_finalize(&vst);
	}

	*out_rows = rows;
	*out_n = n;
	return true;
}

static void free_pivoted_keys(I18n_Key_Row *rows, size_t nrows, size_t nlangs) {
	for (size_t i = 0; i < nrows; ++i) {
		for (size_t j = 0; j < nlangs; ++j) {
			free(rows[i].vals[j]);
		}
		free(rows[i].vals);
		free(rows[i].key);
	}
	free(rows);
}

static const MD_Pivot_Def i18n_keys_pivot = {
	.table         = "translations",
	.group_col     = "trans_key",
	.dim_fk_col    = "language_id",
	.val_col       = "trans_value",
	.dim_table     = "languages",
	.dim_code_col  = "code",
	.dim_label_col = "name",
	.dim_where     = "is_active = 1",
	.field_prefix  = "val_",
	.soft_delete   = 1,
};

static MD_Columns md_i18n_keys_columns = MD_COLS_INIT(
	MD_FIELD("trans_key", "Key", COL_TYPE_TEXT),
	MD_PIVOT_TABLE("translations", "Languages", &i18n_keys_pivot),
);

void serve_pos_i18n_keys(Serve_Context *sc) {
	MD_MasterConfig config = {
		.table = "translations",
		.title = "Translation Keys",
		.id_column = "trans_key",
		.crud_path = "/pos/i18n/keys",
		.cols = md_i18n_keys_columns,
		.group_by = "trans_key",
		.order_by = "trans_key ASC",
		.id_param = "trans_key",
		.soft_delete = 1,
		.toolbar_html =
			"<div class=\"mb-3 flex items-center gap-2 text-sm\">"
			"<a href=\"/pos/i18n\" class=\"px-2 py-1.5 border "
			"cat:border-gray-300 cat:bg-gray-100 cat:hover:bg-gray-300\">"
			"Languages</a></div>",
		.style = {
			.header_bg = "cat:bg-gray-200",
			.header_text = "cat:text-gray-700",
			.header_size = "text-sm",
			.cell_text = "cat:text-gray-700",
			.cell_size = "text-sm",
		},
	};
	serve_master_child(sc, &config);
}

void serve_pos_i18n_keys_create(Serve_Context *sc) {
	String_View req = sb_to_sv(sc->request);
	String_View body = sb_to_sv(sc->body);
	String_View key = form_text(req, body, "trans_key");
	if (!i18n_key_valid(key)) {
		http_render_response(sc, 400, "text/plain",
							 sv_from_cstr("Invalid trans_key (use [A-Za-z0-9._-]+)."));
		return;
	}

	db_t *db = db_acquire(DB_PRIMARY);
	if (db == NULL) {
		serve_error(sc, 500);
		return;
	}
	I18n_Key_Lang *langs = NULL;
	size_t nlangs = 0;
	if (!load_active_langs(db, &langs, &nlangs) || nlangs == 0) {
		free(langs);
		db_release(db);
		serve_error(sc, 500);
		return;
	}

	bool any_val = false;
	String_View *vals = calloc(nlangs, sizeof(*vals));
	if (vals == NULL) {
		free(langs);
		db_release(db);
		serve_error(sc, 500);
		return;
	}
	for (size_t i = 0; i < nlangs; ++i) {
		vals[i] = form_text(req, body, temp_sprintf("val_%s", langs[i].code));
		if (vals[i].count > 0) {
			any_val = true;
		}
	}
	if (!any_val) {
		free(vals);
		free(langs);
		db_release(db);
		http_render_response(sc, 400, "text/plain",
							 sv_from_cstr("Provide at least one language value."));
		return;
	}

	if (!sql_txn_begin(db)) {
		free(vals);
		free(langs);
		db_release(db);
		serve_error(sc, 500);
		return;
	}

	sql_stmt chk = {0};
	bool exists = sql_prepare_bind(db,
								   "SELECT 1 FROM translations WHERE trans_key = ? LIMIT 1;",
								   &chk, SQL_SV(key))
		&& sql_step(&chk) == SQL_ROW;
	sql_finalize(&chk);
	if (exists) {
		sql_txn_rollback(db);
		free(vals);
		free(langs);
		db_release(db);
		http_render_response(sc, 409, "text/plain",
							 sv_from_cstr("Translation key already exists."));
		return;
	}

	static const char ins_q[] =
		"INSERT INTO translations (id, language_id, trans_key, trans_value) "
		"VALUES (?, ?, ?, ?);";
	bool ok = true;
	for (size_t i = 0; ok && i < nlangs; ++i) {
		if (vals[i].count == 0) {
			continue;
		}
		char id[37] = {0};
		ok = webc_uuid(id)
		  && sql_exec(db, ins_q,
					  SQL_SV(sv_from_cstr(id)),
					  SQL_SV(sv_from_cstr(langs[i].id)),
					  SQL_SV(key),
					  SQL_SV(vals[i]));
	}
	const char *key_s = temp_sprintf("%.*s", (int)key.count, key.data);
	if (ok) {
		ok = audit_log(db, sc, "translations", key_s, "INSERT", NULL, NULL, NULL);
	}
	free(vals);
	free(langs);
	if (!i18n_txn_finish(db, ok)) {
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, "/pos/i18n/keys");
}

void serve_pos_i18n_keys_update(Serve_Context *sc) {
	String_View req = sb_to_sv(sc->request);
	String_View body = sb_to_sv(sc->body);
	String_View key = form_text(req, body, "trans_key");
	if (!i18n_key_valid(key)) {
		serve_error(sc, 400);
		return;
	}

	db_t *db = db_acquire(DB_PRIMARY);
	if (db == NULL) {
		serve_error(sc, 500);
		return;
	}
	I18n_Key_Lang *langs = NULL;
	size_t nlangs = 0;
	if (!load_active_langs(db, &langs, &nlangs) || !sql_txn_begin(db)) {
		free(langs);
		db_release(db);
		serve_error(sc, 500);
		return;
	}

	static const char upd_q[] =
		"UPDATE translations SET trans_value = ?, updated_at = @NOW_UTC, "
		"deleted_at = NULL WHERE language_id = ? AND trans_key = ?;";
	static const char ins_q[] =
		"INSERT INTO translations (id, language_id, trans_key, trans_value) "
		"VALUES (?, ?, ?, ?);";
	static const char clr_q[] =
		"UPDATE translations SET deleted_at = @NOW_UTC, updated_at = @NOW_UTC "
		"WHERE language_id = ? AND trans_key = ? AND deleted_at IS NULL;";

	bool ok = true;
	for (size_t i = 0; ok && i < nlangs; ++i) {
		String_View val = form_text(req, body,
									temp_sprintf("val_%s", langs[i].code));
		if (val.count == 0) {
			ok = sql_exec(db, clr_q,
						  SQL_SV(sv_from_cstr(langs[i].id)),
						  SQL_SV(key));
			continue;
		}
		sql_stmt st = {0};
		bool uok = sql_prepare(db, upd_q, &st)
			&& sql_bind(&st, 1, SQL_SV(val))
			&& sql_bind(&st, 2, SQL_SV(sv_from_cstr(langs[i].id)))
			&& sql_bind(&st, 3, SQL_SV(key))
			&& sql_final_step(&st);
		long long changed = -1;
		if (uok) {
			changed = sql_stmt_changes(&st);
		}
		sql_finalize(&st);
		if (!uok) {
			ok = false;
			break;
		}
		if (changed == 0) {
			char id[37] = {0};
			ok = webc_uuid(id)
			  && sql_exec(db, ins_q,
						  SQL_SV(sv_from_cstr(id)),
						  SQL_SV(sv_from_cstr(langs[i].id)),
						  SQL_SV(key),
						  SQL_SV(val));
		}
	}
	const char *key_s = temp_sprintf("%.*s", (int)key.count, key.data);
	if (ok) {
		ok = audit_log(db, sc, "translations", key_s, "UPDATE", NULL, NULL, NULL);
	}
	free(langs);
	if (!i18n_txn_finish(db, ok)) {
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, "/pos/i18n/keys");
}

static void i18n_keys_set_deleted(Serve_Context *sc, bool restore) {
	String_View req = sb_to_sv(sc->request);
	String_View body = sb_to_sv(sc->body);
	String_View key = form_text(req, body, "trans_key");
	if (!i18n_key_valid(key)) {
		serve_error(sc, 400);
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

	bool ok = false;
	const char *action = "SOFT_DELETE";
	const char *redir = "/pos/i18n/keys";
	if (restore) {
		static const char q[] =
			"UPDATE translations SET deleted_at = NULL, updated_at = @NOW_UTC "
			"WHERE trans_key = ? AND deleted_at IS NOT NULL;";
		ok = sql_exec(db, q, SQL_SV(key));
		action = "RESTORE";
		redir = "/pos/i18n/keys?deleted=1";
	} else {
		static const char q[] =
			"UPDATE translations SET deleted_at = @NOW_UTC, updated_at = @NOW_UTC "
			"WHERE trans_key = ? AND deleted_at IS NULL;";
		ok = sql_exec(db, q, SQL_SV(key));
	}
	const char *key_s = temp_sprintf("%.*s", (int)key.count, key.data);
	if (ok) {
		ok = audit_log(db, sc, "translations", key_s, action, NULL, NULL, NULL);
	}
	if (!i18n_txn_finish(db, ok)) {
		serve_error(sc, 500);
		return;
	}
	http_render_redirect(sc, 302, redir);
}

void serve_pos_i18n_keys_delete(Serve_Context *sc) {
	i18n_keys_set_deleted(sc, false);
}

void serve_pos_i18n_keys_restore(Serve_Context *sc) {
	i18n_keys_set_deleted(sc, true);
}
