#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "src/db/seed.h"
#include "src/http/serve.h"
#include "src/http/utils.h"

#define I18N_TSV_PATH "./resource/i18n.tsv"
#define I18N_TSV_HEADER "# trans_key\tlang_code\ttrans_value"

typedef struct {
	char id[40];
	char code[16];
} Seed_Lang;

typedef struct {
	Seed_Lang *langs;
	size_t nlangs;
	size_t applied;
} I18n_Apply_Ctx;

typedef struct {
	char *key;
	char *lang;
	char *val;
} I18n_Pair;

typedef struct {
	I18n_Pair *items;
	size_t count;
	size_t capacity;
} I18n_Pairs;

static void i18n_pairs_free(I18n_Pairs *ps) {
	for (size_t i = 0; i < ps->count; ++i) {
		free(ps->items[i].key);
		free(ps->items[i].lang);
		free(ps->items[i].val);
	}
	free(ps->items);
	memset(ps, 0, sizeof(*ps));
}

static bool load_langs(db_t *db, Seed_Lang **out, size_t *out_n) {
	*out = NULL;
	*out_n = 0;
	sql_stmt st = {0};
	if (!sql_prepare(db, "SELECT id, code FROM languages WHERE deleted_at IS NULL;", &st)) {
		return false;
	}
	Seed_Lang *items = NULL;
	size_t count = 0;
	size_t cap = 0;
	Sql_Step rc = SQL_DONE;
	while ((rc = sql_step(&st)) == SQL_ROW) {
		const char *id = sql_col_text(&st, 0);
		const char *code = sql_col_text(&st, 1);
		if (id == NULL || id[0] == '\0' || code == NULL || code[0] == '\0') {
			continue;
		}
		if (count == cap) {
			size_t next_cap = 8;
			if (cap != 0) {
				next_cap = cap * 2;
			}
			Seed_Lang *grown = realloc(items, next_cap * sizeof(*grown));
			if (grown == NULL) {
				free(items);
				sql_finalize(&st);
				return false;
			}
			items = grown;
			cap = next_cap;
		}
		snprintf(items[count].id, sizeof(items[count].id), "%s", id);
		snprintf(items[count].code, sizeof(items[count].code), "%s", code);
		++count;
	}
	sql_finalize(&st);
	if (rc != SQL_DONE) {
		free(items);
		return false;
	}
	*out = items;
	*out_n = count;
	return true;
}

static const char *lang_id_for(const Seed_Lang *langs, size_t n,
							   String_View code) {
	for (size_t i = 0; i < n; ++i) {
		if (strlen(langs[i].code) == code.count
			&& memcmp(langs[i].code, code.data, code.count) == 0) {
			return langs[i].id;
		}
	}
	return NULL;
}

static bool i18n_apply_row(db_t *db, const String_View *f,
						   size_t nf, void *raw_ctx) {
	I18n_Apply_Ctx *ctx = raw_ctx;
	if (nf != 3) {
		nob_log(NOB_ERROR, "seed_i18n: expected 3 columns, got %zu", nf);
		return false;
	}
	static const char ins_q[] =
		"@INSERT_IGNORE INTO translations (id, language_id, trans_key, trans_value) "
		"VALUES (?, ?, ?, ?)@ON_CONFLICT_IGNORE;";
	static const char del_q[] =
		"UPDATE translations SET deleted_at = @NOW_UTC, updated_at = @NOW_UTC "
		"WHERE language_id = ? AND trans_key = ? AND deleted_at IS NULL "
		"AND updated_at = created_at;";

	bool tombstone = (f[0].count == 1 && f[0].data[0] == 'D');
	String_View key = f[0];
	String_View lang = f[1];
	String_View val = f[2];
	if (tombstone) {
		key = f[1];
		lang = f[2];
	}
	const char *lid = lang_id_for(ctx->langs, ctx->nlangs, lang);
	if (lid == NULL) {
		nob_log(NOB_WARNING, "seed_i18n: unknown lang `%.*s` for `%.*s`",
				(int)lang.count, lang.data, (int)key.count, key.data);
		return true;
	}

	bool ok = false;
	if (tombstone) {
		ok = sql_exec(db, del_q, SQL_SV(sv_from_cstr(lid)), SQL_SV(key));
	} else {
		char id[37] = {0};
		if (webc_uuid(id)) {
			ok = sql_exec(db, ins_q,
						  SQL_SV(sv_from_cstr(id)),
						  SQL_SV(sv_from_cstr(lid)),
						  SQL_SV(key),
						  SQL_SV(val));
		}
	}
	if (ok) {
		++ctx->applied;
	}
	return ok;
}

static bool i18n_apply(db_t *db, const Seed_Ctx *ctx) {
	I18n_Apply_Ctx actx = {0};
	if (!load_langs(db, &actx.langs, &actx.nlangs)) {
		return false;
	}
	bool ok = seed_tsv_iter(db, ctx->data, ctx->size, true,
							i18n_apply_row, &actx);
	free(actx.langs);
	return ok;
}

static bool load_db_pairs(db_t *db, I18n_Pairs *out) {
	memset(out, 0, sizeof(*out));
	static const char q[] =
		"SELECT t.trans_key, l.code, t.trans_value "
		"FROM translations t "
		"JOIN languages l ON l.id = t.language_id "
		"WHERE t.deleted_at IS NULL AND l.deleted_at IS NULL "
		"ORDER BY t.trans_key ASC, l.code ASC;";
	sql_stmt st = {0};
	if (!sql_prepare(db, q, &st)) {
		return false;
	}
	Sql_Step rc = SQL_DONE;
	while ((rc = sql_step(&st)) == SQL_ROW) {
		const char *k = sql_col_text(&st, 0);
		const char *l = sql_col_text(&st, 1);
		const char *v = sql_col_text(&st, 2);
		if (k == NULL || l == NULL) {
			continue;
		}
		if (v == NULL) {
			v = "";
		}
		I18n_Pair p = {
			.key = strdup(k),
			.lang = strdup(l),
			.val = strdup(v),
		};
		if (p.key == NULL || p.lang == NULL || p.val == NULL) {
			free(p.key);
			free(p.lang);
			free(p.val);
			sql_finalize(&st);
			i18n_pairs_free(out);
			return false;
		}
		da_append(out, p);
	}
	sql_finalize(&st);
	if (rc != SQL_DONE) {
		i18n_pairs_free(out);
		return false;
	}
	return true;
}

static bool i18n_export_cb(db_t *db, const char *path) {
	I18n_Pairs rows = {0};
	if (!load_db_pairs(db, &rows)) {
		return false;
	}
	String_Builder body = {0};
	for (size_t i = 0; i < rows.count; ++i) {
		seed_tsv_escape_append(&body, rows.items[i].key);
		sb_append_cstr(&body, "\t");
		seed_tsv_escape_append(&body, rows.items[i].lang);
		sb_append_cstr(&body, "\t");
		seed_tsv_escape_append(&body, rows.items[i].val);
		sb_append_cstr(&body, "\n");
	}
	bool ok = seed_tsv_write_atomic(path, I18N_TSV_HEADER, &body, rows.count);
	sb_free(body);
	i18n_pairs_free(&rows);
	return ok;
}

static bool i18n_collect_row(db_t *db, const String_View *f,
							 size_t nf, void *raw_ctx) {
	(void)db;
	if (nf != 3) {
		return false;
	}
	if (f[0].count == 1 && f[0].data[0] == 'D') {
		return true;
	}
	I18n_Pairs *ps = raw_ctx;
	I18n_Pair p = {
		.key = strndup(f[0].data, f[0].count),
		.lang = strndup(f[1].data, f[1].count),
		.val = strndup(f[2].data, f[2].count),
	};
	if (p.key == NULL || p.lang == NULL || p.val == NULL) {
		free(p.key);
		free(p.lang);
		free(p.val);
		return false;
	}
	da_append(ps, p);
	return true;
}

static const I18n_Pair *find_pair(const I18n_Pairs *ps,
								  const char *key, const char *lang) {
	for (size_t i = 0; i < ps->count; ++i) {
		if (strcmp(ps->items[i].key, key) == 0
			&& strcmp(ps->items[i].lang, lang) == 0) {
			return &ps->items[i];
		}
	}
	return NULL;
}

static bool i18n_diff_cb(db_t *db, const char *path, bool *has_diff) {
	if (has_diff != NULL) {
		*has_diff = false;
	}
	String_Builder disk = {0};
	const char *data = NULL;
	size_t size = 0;
	I18n_Pairs file_rows = {0};
	if (seed_load_source(path, true, &disk, &data, &size)) {
		if (!seed_tsv_iter(db, data, size, true, i18n_collect_row, &file_rows)) {
			sb_free(disk);
			i18n_pairs_free(&file_rows);
			return false;
		}
	}
	sb_free(disk);

	I18n_Pairs db_rows = {0};
	if (!load_db_pairs(db, &db_rows)) {
		i18n_pairs_free(&file_rows);
		return false;
	}

	bool diff = false;
	for (size_t i = 0; i < db_rows.count; ++i) {
		const I18n_Pair *d = &db_rows.items[i];
		const I18n_Pair *fr = find_pair(&file_rows, d->key, d->lang);
		if (fr == NULL) {
			printf("+ %s\t%s\t%s\n", d->key, d->lang, d->val);
			diff = true;
		} else if (strcmp(fr->val, d->val) != 0) {
			printf("~ %s\t%s\tfile=[%s] db=[%s]\n",
				   d->key, d->lang, fr->val, d->val);
			diff = true;
		}
	}
	for (size_t i = 0; i < file_rows.count; ++i) {
		const I18n_Pair *fr = &file_rows.items[i];
		if (find_pair(&db_rows, fr->key, fr->lang) == NULL) {
			printf("- %s\t%s\t%s\n", fr->key, fr->lang, fr->val);
			diff = true;
		}
	}

	i18n_pairs_free(&file_rows);
	i18n_pairs_free(&db_rows);
	if (has_diff != NULL) {
		*has_diff = diff;
	}
	return true;
}

void i18n_dev_export_if_enabled(void) {
	if (!webc_dev_mode()) {
		return;
	}
	db_t *db = db_acquire_mode(DB_PRIMARY, DB_ACCESS_RO);
	if (db == NULL) {
		return;
	}
	(void)seed_export(db, "i18n", I18N_TSV_PATH);
	db_release(db);
}

const Seed_Spec seed_spec_i18n = {
	.name         = "i18n",
	.store        = &DB_PRIMARY,
	.modes        = SEED_ONCE | SEED_DEV | SEED_CLI,
	.gate         = SEED_GATE_SHA256,
	.gate_arg     = "sys.i18n_seed_sha256",
	.source_path  = I18N_TSV_PATH,
	.tsv_unescape = true,
	.apply        = i18n_apply,
	.export_tsv   = i18n_export_cb,
	.diff_tsv     = i18n_diff_cb,
};
