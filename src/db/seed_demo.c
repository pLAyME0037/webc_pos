#include <stdlib.h>
#include <string.h>

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "sql.h"
#include "seed.h"
#include "src/http/serve.h"


// ---- geo_admin.tsv loader ------------------------------------------------
// TSV row shapes (type-tagged, tab separated):
//   P id prov_id name_kh name_en
//   D id dist_id province_id type name_kh name_en
//   C id comm_id district_id name_kh name_en
//   V id vill_id commune_id name_kh name_en is_not_active   (\N = NULL)

/* 'it''s' is the portable SQL text literal in all three dialects.
 * Mysql treats '\' as an escape by default, so double it. */
static void sb_sql_text(String_Builder *sb, String_View s, bool escape_bs) {
    sb_append_cstr(sb, "'");
    for (size_t i = 0; i < s.count; ++i) {
        if (s.data[i] == '\'') sb_append_cstr(sb, "''");
        else if (escape_bs && s.data[i] == '\\') sb_append_cstr(sb, "\\\\");
        else sb_append_buf(sb, s.data + i, 1);
    }
    sb_append_cstr(sb, "'");
}

// Batched literal INSERTs, one statement per GEO_BATCH_ROWS rows: the
// mysql exec_script splitter is semicolon-naive, so the geo data must not
// travel as a script - every batch goes through sql_exec0 as a single
// statement (no '?' parameters either, so no per-row prepare roundtrips).
#define GEO_BATCH_ROWS 500

static bool seed_geo_insert(db_t *db, const char *table, const char *cols,
                            size_t nfields, char type,
                            const unsigned char *bytes, size_t size)
{
    String_Builder sb = {0};
    bool ok = true;
    size_t pending = 0;
    bool escape_bs = db && db->drv && db->drv->meta.name
                     && strcmp(db->drv->meta.name, "mysql") == 0;
    const char *p = (const char *) bytes;
    const char *end = p + size;

    while (ok && p < end) {
        const char *nl = memchr(p, '\n', (size_t) (end - p));
        const char *line_end = nl ? nl : end;
        if ((size_t) (line_end - p) >= 2 && p[0] == type && p[1] == '\t') {
            String_View f[8];
            size_t nf = 0;
            const char *q = p;
            while (nf < 8 && q < line_end) {
                const char *tab = memchr(q, '\t', (size_t) (line_end - q));
                const char *fe = tab ? tab : line_end;
                f[nf++] = sv_from_parts(q, (size_t) (fe - q));
                q = tab ? tab + 1 : line_end;
            }
            if (nf != nfields + 1) {
                nob_log(NOB_ERROR, "seed_geo: %c row has %zu fields "
                        "(want %zu): %.*s", type, nf, nfields + 1,
                        (int) (line_end - p), p);
                ok = false;
                break;
            }
            if (pending == 0) {
                sb_appendf(&sb, "INSERT INTO %s (%s) VALUES", table, cols);
            } else {
                sb_append_cstr(&sb, ",");
            }
            sb_append_cstr(&sb, " (");
            for (size_t i = 1; i < nf; ++i) {
                if (i > 1) sb_append_cstr(&sb, ", ");
                bool is_null = type == 'V' && i == nf - 1
                    && f[i].count == 2 && f[i].data[0] == '\\'
                    && f[i].data[1] == 'N';
                if (is_null) sb_append_cstr(&sb, "NULL");
                else sb_sql_text(&sb, f[i], escape_bs);
            }
            sb_append_cstr(&sb, ")");
            if (++pending >= GEO_BATCH_ROWS) {
                sb_append_null(&sb);
                ok = sql_exec0(db, sb.items);
                sb.count = 0;
                pending = 0;
            }
        }
        p = nl ? nl + 1 : end;
    }
    if (ok && pending > 0) {
        sb_append_null(&sb);
        ok = sql_exec0(db, sb.items);
    }
    if (!ok) nob_log(NOB_ERROR, "seed_geo: %s: %s", table, db_errmsg(db));
    sb_free(sb);
    return ok;
}

static bool geo_apply(db_t *db, const Seed_Ctx *ctx) {
	const unsigned char *data = (const unsigned char *)ctx->data;
	size_t size = ctx->size;
	if (!seed_geo_insert(db, "provinces", "id, prov_id, name_kh, name_en",
						 4, 'P', data, size)) {
		return false;
	}
	if (!seed_geo_insert(db, "districts",
						 "id, dist_id, province_id, type, name_kh, name_en",
						 6, 'D', data, size)) {
		return false;
	}
	if (!seed_geo_insert(db, "communes",
						 "id, comm_id, district_id, name_kh, name_en",
						 5, 'C', data, size)) {
		return false;
	}
	if (!seed_geo_insert(db, "villages",
						 "id, vill_id, commune_id, name_kh, name_en, "
						 "is_not_active",
						 6, 'V', data, size)) {
		return false;
	}
	return true;
}

const Seed_Spec seed_spec_demo = {
	.name     = "demo",
	.store    = &DB_PRIMARY,
	.modes    = SEED_DEMO | SEED_CLI,
	.gate     = SEED_GATE_EMPTY_SQL,
	.gate_arg = "SELECT COUNT(*) FROM org_units WHERE id = 'sd-ou-phm';",
};

const Seed_Spec seed_spec_geo = {
	.name        = "geo",
	.store       = &DB_GEO,
	.modes       = SEED_ONCE | SEED_CLI,
	.gate        = SEED_GATE_EMPTY_SQL,
	.gate_arg    = "SELECT COUNT(*) FROM provinces;",
	.source_path = "./seeds/geo_admin.tsv",
	.apply       = geo_apply,
};

const Seed_Spec seed_spec_baseline = {
	.name     = "baseline",
	.store    = &DB_PRIMARY,
	.modes    = SEED_ONCE | SEED_CLI,
	.gate     = SEED_GATE_EMPTY_SQL,
	.gate_arg = "SELECT COUNT(*) FROM currencies;",
};
