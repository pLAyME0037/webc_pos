#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/platform/platform.h"

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "src/core/sha256.h"
#include "src/db/seed.h"
#include "src/http/serve.h"
#include "src/http/utils.h"

#define SEED_MAX_SPECS 32

extern const Seed_Spec seed_spec_baseline;
extern const Seed_Spec seed_spec_i18n;
extern const Seed_Spec seed_spec_demo;
extern const Seed_Spec seed_spec_geo;

static const Seed_Spec *g_seeds[SEED_MAX_SPECS];
static size_t g_seed_count = 0;
static bool g_seeds_init = false;

static void seed_register_builtins(void) {
	if (g_seeds_init) {
		return;
	}
	g_seeds_init = true;
	seed_register(&seed_spec_baseline);
	seed_register(&seed_spec_i18n);
	seed_register(&seed_spec_demo);
	seed_register(&seed_spec_geo);
}

bool seed_register(const Seed_Spec *spec) {
	if (spec == NULL || spec->name == NULL || spec->name[0] == '\0') {
		return false;
	}
	seed_register_builtins();
	for (size_t i = 0; i < g_seed_count; ++i) {
		if (strcmp(g_seeds[i]->name, spec->name) == 0) {
			g_seeds[i] = spec;
			return true;
		}
	}
	if (g_seed_count >= SEED_MAX_SPECS) {
		return false;
	}
	g_seeds[g_seed_count++] = spec;
	return true;
}

const Seed_Spec *seed_find(const char *name) {
	seed_register_builtins();
	if (name == NULL || name[0] == '\0') {
		return NULL;
	}
	for (size_t i = 0; i < g_seed_count; ++i) {
		if (strcmp(g_seeds[i]->name, name) == 0) {
			return g_seeds[i];
		}
	}
	return NULL;
}

size_t seed_count(void) {
	seed_register_builtins();
	return g_seed_count;
}

const Seed_Spec *seed_at(size_t index) {
	seed_register_builtins();
	if (index >= g_seed_count) {
		return NULL;
	}
	return g_seeds[index];
}

bool webc_demo_enabled(void) {
	const char *v = getenv("WEBC_DEMO");
	return v != NULL && v[0] != '\0' && strcmp(v, "0") != 0;
}

bool seed_gate_empty(db_t *db, const char *count_sql, bool *empty) {
	sql_stmt st = {0};
	if (!sql_prepare(db, count_sql, &st)) {
		return false;
	}
	Sql_Step rc = sql_step(&st);
	long long rows = -1;
	if (rc == SQL_ROW) {
		rows = sql_col_int64(&st, 0);
	}
	sql_finalize(&st);
	if (rc != SQL_ROW) {
		return false;
	}
	*empty = (rows == 0);
	return true;
}

static const char *seed_sql_dialect_name(const db_t *db) {
	if (db != NULL && db->drv != NULL && db->drv->meta.name != NULL) {
		if (strcmp(db->drv->meta.name, "sqlite") == 0) {
			return "sqlite3";
		}
		return db->drv->meta.name;
	}
	return "sqlite3";
}

bool seed_exec_dialect_sql(db_t *db, const char *stem) {
	if (db == NULL || stem == NULL || stem[0] == '\0') {
		return false;
	}
	const char *dialect = seed_sql_dialect_name(db);
	const char *dialect_path = temp_sprintf("./seeds/%s.%s.sql", stem, dialect);
	String_Builder disk_buf = {0};
	const char *data = NULL;
	size_t size = 0;
	bool prefer_disk = webc_dev_mode();
	bool is_portable = false;

	if (!seed_load_source(dialect_path, prefer_disk, &disk_buf, &data, &size)) {
		const char *portable_path = temp_sprintf("./seeds/%s.sql", stem);
		if (!seed_load_source(portable_path, prefer_disk,
							  &disk_buf, &data, &size)) {
			nob_log(NOB_ERROR, "seed: neither %s nor %s found",
					dialect_path, portable_path);
			sb_free(disk_buf);
			return false;
		}
		is_portable = true;
	}

	String_Builder script = {0};
	sb_append_buf(&script, data, size);
	sb_append_null(&script);

	bool ok = false;
	if (is_portable) {
		char *rewritten = sql_rewrite_query(db->drv, script.items);
		const char *sql = rewritten;
		if (sql == NULL) {
			sql = script.items;
		}
		ok = sql_exec_script(db, sql);
		if (!ok) {
			nob_log(NOB_ERROR, "seed: ./seeds/%s.sql: %s", stem, db_errmsg(db));
		}
		free(rewritten);
	} else {
		ok = sql_exec_script(db, script.items);
		if (!ok) {
			nob_log(NOB_ERROR, "seed: %s: %s", dialect_path, db_errmsg(db));
		}
	}
	sb_free(script);
	sb_free(disk_buf);
	return ok;
}

bool seed_load_source(const char *path, bool prefer_disk,
					  String_Builder *disk_buf,
					  const char **out_data, size_t *out_size)
{
	if (path == NULL || path[0] == '\0') {
		return false;
	}
	if (prefer_disk && file_exists(path) > 0) {
		if (read_entire_file(path, disk_buf)) {
			*out_data = disk_buf->items;
			*out_size = disk_buf->count;
			return true;
		}
		sb_free(*disk_buf);
		memset(disk_buf, 0, sizeof(*disk_buf));
	}

	const unsigned char *bdata = NULL;
	size_t bsize = 0;
	if (bundle_find_data(path, &bdata, &bsize)) {
		*out_data = (const char *)bdata;
		*out_size = bsize;
		return true;
	}

	if (!prefer_disk && file_exists(path) > 0) {
		if (read_entire_file(path, disk_buf)) {
			*out_data = disk_buf->items;
			*out_size = disk_buf->count;
			return true;
		}
	}
	return false;
}

bool seed_sha_get(db_t *db, const char *cfg_key, char out[65]) {
	out[0] = '\0';
	static const char q[] =
		"SELECT COALESCE(config_value, '') FROM system_configs "
		"WHERE config_key = ? AND deleted_at IS NULL LIMIT 1;";
	sql_stmt st = {0};
	if (!sql_prepare(db, q, &st)
		|| !sql_bind(&st, 1, SQL_SV(sv_from_cstr(cfg_key)))) {
		sql_finalize(&st);
		return false;
	}
	Sql_Step rc = sql_step(&st);
	if (rc == SQL_ROW) {
		const char *v = sql_col_text(&st, 0);
		if (v != NULL) {
			snprintf(out, 65, "%s", v);
		}
	}
	sql_finalize(&st);
	return rc == SQL_ROW || rc == SQL_DONE;
}

bool seed_sha_set(db_t *db, const char *cfg_key, const char sha[65]) {
	static const char upd[] =
		"UPDATE system_configs SET config_value = ?, updated_at = @NOW_UTC, "
		"deleted_at = NULL WHERE config_key = ?;";
	sql_stmt st = {0};
	bool ok = sql_prepare(db, upd, &st)
		&& sql_bind(&st, 1, SQL_SV(sv_from_cstr(sha)))
		&& sql_bind(&st, 2, SQL_SV(sv_from_cstr(cfg_key)))
		&& sql_final_step(&st);
	long long changed = -1;
	if (ok) {
		changed = sql_stmt_changes(&st);
	}
	sql_finalize(&st);
	if (!ok) {
		return false;
	}
	if (changed > 0) {
		return true;
	}

	char id[37] = {0};
	if (!webc_uuid(id)) {
		return false;
	}
	static const char ins[] =
		"INSERT INTO system_configs (id, config_key, config_value, is_encrypted) "
		"VALUES (?, ?, ?, 0);";
	return sql_exec(db, ins,
					SQL_SV(sv_from_cstr(id)),
					SQL_SV(sv_from_cstr(cfg_key)),
					SQL_SV(sv_from_cstr(sha)));
}

static String_View tsv_unescape_temp(String_View s) {
	if (s.count == 0 || memchr(s.data, '\\', s.count) == NULL) {
		return s;
	}
	char *out = temp_alloc(s.count + 1);
	if (out == NULL) {
		return s;
	}
	size_t j = 0;
	for (size_t i = 0; i < s.count; ++i) {
		if (s.data[i] == '\\' && i + 1 < s.count) {
			char next = s.data[i + 1];
			if (next == '\\') { out[j++] = '\\'; ++i; continue; }
			if (next == 't')  { out[j++] = '\t'; ++i; continue; }
			if (next == 'n')  { out[j++] = '\n'; ++i; continue; }
			if (next == 'r')  { out[j++] = '\r'; ++i; continue; }
		}
		out[j++] = s.data[i];
	}
	out[j] = '\0';
	return sv_from_parts(out, j);
}

bool seed_tsv_iter(db_t *db, const char *data, size_t size,
				   bool unescape, Seed_Tsv_Row_Cb cb, void *ctx) {
	const char *p = data;
	const char *end = data + size;

	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		const char *line_end = end;
		if (nl != NULL) {
			line_end = nl;
		}
		size_t line_len = (size_t)(line_end - p);
		if (line_len > 0 && p[line_len - 1] == '\r') {
			--line_len;
		}
		if (line_len > 0 && p[0] != '#') {
			size_t mark = temp_save();
			String_View fields[SEED_TSV_MAX_COLS];
			size_t nf = 0;
			const char *q = p;
			const char *stop = p + line_len;
			for (;;) {
				if (nf >= SEED_TSV_MAX_COLS) {
					temp_rewind(mark);
					nob_log(NOB_ERROR, "seed_tsv: row exceeds %d columns",
							SEED_TSV_MAX_COLS);
					return false;
				}
				const char *tab = memchr(q, '\t', (size_t)(stop - q));
				const char *fe = stop;
				if (tab != NULL) {
					fe = tab;
				}
				String_View f = sv_from_parts(q, (size_t)(fe - q));
				if (unescape) {
					f = tsv_unescape_temp(f);
				}
				fields[nf++] = f;
				if (tab == NULL) {
					break;
				}
				q = tab + 1;
			}
			bool ok = cb(db, fields, nf, ctx);
			temp_rewind(mark);
			if (!ok) {
				return false;
			}
		}
		if (nl == NULL) {
			break;
		}
		p = nl + 1;
	}
	return true;
}

void seed_tsv_escape_append(String_Builder *sb, const char *s) {
	if (s == NULL) {
		return;
	}
	for (const char *p = s; *p != '\0'; ++p) {
		if (*p == '\\') {
			sb_append_cstr(sb, "\\\\");
		} else if (*p == '\t') {
			sb_append_cstr(sb, "\\t");
		} else if (*p == '\n') {
			sb_append_cstr(sb, "\\n");
		} else if (*p == '\r') {
			sb_append_cstr(sb, "\\r");
		} else {
			sb_append_buf(sb, p, 1);
		}
	}
}

bool seed_tsv_write_atomic(const char *path, const char *header,
						   const String_Builder *body, size_t row_count) {
	String_Builder out = {0};
	if (header != NULL && header[0] != '\0') {
		sb_append_cstr(&out, header);
		sb_append_cstr(&out, "\n");
	}
	if (body != NULL && body->count > 0) {
		sb_append_buf(&out, body->items, body->count);
	}

	char tmp_path[1024];
	snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%llu",
			 path, (unsigned long long)getpid());
	bool ok = write_entire_file(tmp_path, out.items, out.count);
	if (ok) {
		ok = nob_rename(tmp_path, path);
		if (!ok) {
			delete_file(tmp_path);
		}
	}
	if (ok) {
		nob_log(NOB_INFO, "seed export: wrote %zu row(s) to %s",
				row_count, path);
	}
	sb_free(out);
	return ok;
}

static bool seed_exec_spec(db_t *db, const Seed_Spec *spec, unsigned opts) {
	if (db == NULL || spec == NULL) {
		return false;
	}
	bool force = (opts & SEED_OPT_FORCE) != 0;

	if (!force && spec->gate == SEED_GATE_EMPTY_SQL && spec->gate_arg != NULL) {
		bool empty = false;
		if (!seed_gate_empty(db, spec->gate_arg, &empty)) {
			return false;
		}
		if (!empty) {
			return true;
		}
	}

	String_Builder disk_buf = {0};
	const char *data = NULL;
	size_t size = 0;
	char sha[65] = {0};
	const char *sha_key = NULL;

	if (spec->source_path != NULL) {
		if (!seed_load_source(spec->source_path, webc_dev_mode(),
							  &disk_buf, &data, &size)) {
			nob_log(NOB_WARNING, "seed `%s`: %s not found; skipping",
					spec->name, spec->source_path);
			sb_free(disk_buf);
			return true;
		}
		sha256_hex(data, size, sha);

		if (spec->gate == SEED_GATE_SHA256) {
			sha_key = spec->gate_arg;
			if (sha_key == NULL || sha_key[0] == '\0') {
				sha_key = temp_sprintf("sys.seed.%s.sha256", spec->name);
			}
			if (!force) {
				char got[65] = {0};
				if (!seed_sha_get(db, sha_key, got)) {
					sb_free(disk_buf);
					return false;
				}
				if (strcmp(got, sha) == 0) {
					sb_free(disk_buf);
					return true;
				}
			}
		}
	}

	Seed_Ctx ctx = {
		.spec = spec,
		.data = data,
		.size = size,
		.sha256 = sha,
		.opts = opts,
	};

	bool ok = false;
	if (spec->apply != NULL) {
		ok = spec->apply(db, &ctx);
	} else {
		ok = seed_exec_dialect_sql(db, spec->name);
	}
	if (ok && sha_key != NULL) {
		ok = seed_sha_set(db, sha_key, sha);
	}
	if (ok) {
		nob_log(NOB_INFO, "seed: `%s` in place", spec->name);
	}
	sb_free(disk_buf);
	return ok;
}

bool seed_run_store(db_t *db, Db_Id store, unsigned triggers, unsigned opts) {
	seed_register_builtins();
	for (size_t i = 0; i < g_seed_count; ++i) {
		const Seed_Spec *spec = g_seeds[i];
		if (spec->store == NULL || *spec->store != store) {
			continue;
		}
		if ((spec->modes & triggers) == 0) {
			continue;
		}
		if (!seed_exec_spec(db, spec, opts)) {
			return false;
		}
	}
	return true;
}

bool seed_run_one(db_t *db, const char *name, unsigned opts) {
	const Seed_Spec *spec = seed_find(name);
	if (spec == NULL) {
		nob_log(NOB_ERROR, "seed: unknown seed `%s`", name ? name : "");
		return false;
	}
	return seed_exec_spec(db, spec, opts);
}

bool seed_export(db_t *db, const char *name, const char *path) {
	const Seed_Spec *spec = seed_find(name);
	if (spec == NULL || spec->export_tsv == NULL) {
		nob_log(NOB_ERROR, "seed: `%s` does not support export",
				name ? name : "");
		return false;
	}
	const char *target = path;
	if (target == NULL || target[0] == '\0') {
		target = spec->source_path;
	}
	return spec->export_tsv(db, target);
}

bool seed_diff(db_t *db, const char *name, const char *path, bool *has_diff) {
	const Seed_Spec *spec = seed_find(name);
	if (spec == NULL || spec->diff_tsv == NULL) {
		nob_log(NOB_ERROR, "seed: `%s` does not support diff",
				name ? name : "");
		return false;
	}
	const char *target = path;
	if (target == NULL || target[0] == '\0') {
		target = spec->source_path;
	}
	return spec->diff_tsv(db, target, has_diff);
}

// bool seed_baseline_run(db_t *db) {
// 	return seed_run_one(db, "baseline", SEED_OPT_NONE);
// }
//
// bool seed_demo_run(db_t *db) {
// 	return seed_run_one(db, "demo", SEED_OPT_NONE);
// }
//
// bool seed_geo_run(db_t *db) {
// 	return seed_run_one(db, "geo", SEED_OPT_NONE);
// }
