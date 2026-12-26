#include "geo.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields comm_fields = SQL_FIELDS_INIT( 
    { "comm_id", SQLF_TEXT },
    { "name_kh", SQLF_TEXT },
    { "name_en", SQLF_TEXT },
    { "district_id", FLD_OPT|SQLF_TEXT },
);

static const Sql_Fields dist_fields = SQL_FIELDS_INIT( 
    { "dist_id", SQLF_TEXT },
    { "name_kh", SQLF_TEXT },
    { "name_en", SQLF_TEXT },
    { "type",    SQLF_TEXT },
    { "province_id", FLD_OPT|SQLF_TEXT },
);

static const Sql_Fields prov_fields = SQL_FIELDS_INIT(
    { "prov_id", FLD_NONEMPTY|SQLF_TEXT },
    { "name_kh", SQLF_TEXT },
    { "name_en", SQLF_TEXT },
);

// ---- /pos/provinces -----------------------------------------------------

MD_Columns md_provinces_columns = MD_COLS_INIT(
    MD_FIELD("prov_id", "Code", COL_TYPE_TEXT),
    MD_FIELD("name_kh", "Khmer Name", COL_TYPE_TEXT),
    MD_FIELD("name_en", "English Name", COL_TYPE_TEXT),
    MD_FIELD("created_at", "Created", COL_TYPE_DATE | MD_COL_COMPUTED)
);

static bool create_province(db_t *db, const char *id,
                            String_View *values, size_t count)
{
    if (count < prov_fields.count) return false;
    static const char q[] = "INSERT INTO provinces (id, prov_id, name_kh, "
                         "name_en) VALUES (?, ?, ?, ?);";
    return sql_exec(db, q, SQL_SV(sv_from_cstr(id)),
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]));
}

static bool update_province(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < prov_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE provinces SET "
                         "prov_id = COALESCE(NULLIF(?, ''), prov_id), "
                         "name_kh = COALESCE(NULLIF(?, ''), name_kh), "
                         "name_en = COALESCE(NULLIF(?, ''), name_en) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE provinces SET "
                         "prov_id = COALESCE(NULLIF(?, ''), prov_id), "
                         "name_kh = COALESCE(NULLIF(?, ''), name_kh), "
                         "name_en = COALESCE(NULLIF(?, ''), name_en) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE provinces SET "
                         "prov_id = COALESCE(NULLIF($1, ''), prov_id), "
                         "name_kh = COALESCE(NULLIF($2, ''), name_kh), "
                         "name_en = COALESCE(NULLIF($3, ''), name_en) "
                         "WHERE id = $4;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(id));
}

static bool soft_delete_province(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE provinces "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE provinces SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE provinces SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_province(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE provinces SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE provinces SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE provinces SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_provinces(Serve_Context *sc) {
    MD_ChildTab childrens[] = {
    {
        .table       = "districts",
        .title       = "Districts",
        .fk_column   = "province_id",
        .id_column   = "id",
        .crud_path   = "/pos/districts",
        .cols        = md_districts_columns,
    }, {
        .table       = "communes",
        .title       = "Communes",
        .fk_column   = "district_id",
        .fk_subquery = "district_id IN (SELECT id FROM districts WHERE province_id = ?)",
        .id_column   = "id",
        .crud_path   = "/pos/communes",
        .cols        = md_communes_columns,
    }, {
        .table       = "villages",
        .title       = "Villages",
        .fk_column   = "commune_id",
        .fk_subquery = "commune_id IN (SELECT c.id FROM communes c JOIN districts d ON c.district_id = d.id WHERE d.province_id = ?)",
        .id_column   = "id",
        .crud_path   = "/pos/villages",
        .cols        = md_villages_columns,
    }
    };

    MD_MasterConfig config = {
        .table          = "provinces",
        .title          = "Provinces",
        .id_column      = "id",
        .crud_path      = "/pos/provinces",
        .cols           = md_provinces_columns,
        .soft_delete    = 1,
        .children       = childrens,
        .children_count = ARRAY_LEN(childrens)
    };
    serve_master_child(sc, &config);
}

SERVE_GEO_CREATE(pos_provinces, province, prov_fields)
SERVE_GEO_UPDATE(pos_provinces, province, prov_fields)
SERVE_GEO_SOFT_DELETE(pos_provinces, province)

// ---- /pos/districts -----------------------------------------------------

MD_Columns md_districts_columns = MD_COLS_INIT(
    {
        .name     = "type",
        .label    = "Type",
        .flags = COL_TYPE_TEXT
    }, {
        .name     = "name_kh",
        .label    = "Khmer Name",
        .flags = COL_TYPE_TEXT
    }, {
        .name     = "name_en",
        .label    = "English Name",
        .flags = COL_TYPE_TEXT
    }
);

static bool create_district(db_t *db, const char *id,
                            String_View *values, size_t count)
{
    if (count < dist_fields.count) return false;
    static const char q[] =
        "INSERT INTO districts "
        "(id, dist_id, name_kh, name_en, type, province_id) "
        "VALUES (?, ?, ?, ?, ?, ?);";
    return sql_exec(db, q, SQL_SV(sv_from_cstr(id)),
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(values[3]),
        SQL_SV(values[4]));
}

static bool update_district(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < dist_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE districts SET "
                         "dist_id = COALESCE(NULLIF(?, ''), dist_id), "
                         "name_kh = COALESCE(NULLIF(?, ''), name_kh), "
                         "name_en = COALESCE(NULLIF(?, ''), name_en), "
                         "type = COALESCE(NULLIF(?, ''), type), "
                         "province_id = COALESCE(NULLIF(?, ''), province_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE districts SET "
                         "dist_id = COALESCE(NULLIF(?, ''), dist_id), "
                         "name_kh = COALESCE(NULLIF(?, ''), name_kh), "
                         "name_en = COALESCE(NULLIF(?, ''), name_en), "
                         "type = COALESCE(NULLIF(?, ''), type), "
                         "province_id = COALESCE(NULLIF(?, ''), province_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE districts SET "
                         "dist_id = COALESCE(NULLIF($1, ''), dist_id), "
                         "name_kh = COALESCE(NULLIF($2, ''), name_kh), "
                         "name_en = COALESCE(NULLIF($3, ''), name_en), "
                         "type = COALESCE(NULLIF($4, ''), type), "
                         "province_id = COALESCE(NULLIF($5, ''), province_id) "
                         "WHERE id = $6;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(values[3]),
        SQL_SV(values[4]),
        SQL_SV(id));
}

static bool soft_delete_district(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE districts "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE districts SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE districts SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_district(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE districts SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE districts SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE districts SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_districts(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "districts",
        .title          = "Districts",
        .id_column      = "id",
        .crud_path      = "/pos/districts",
        .cols           = MD_COLS(
            { .name = "type",    .label = "Type",         .flags = COL_TYPE_TEXT },
            { .name = "name_kh", .label = "Khmer Name",   .flags = COL_TYPE_TEXT }, 
            { .name = "name_en", .label = "English Name", .flags = COL_TYPE_TEXT },
            { .name = "dist_id", .label = "Code",         .flags = COL_TYPE_TEXT|MD_COL_FORM_ONLY},
            MD_FK("province_id", "Province", "provinces", "name_kh", COL_TYPE_FK_SELECT|MD_COL_FORM_ONLY),
        ),
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}

SERVE_GEO_CREATE(pos_districts, district, dist_fields)
SERVE_GEO_UPDATE(pos_districts, district, dist_fields)
SERVE_GEO_SOFT_DELETE(pos_districts, district)

// ---- /pos/communes ------------------------------------------------------

MD_Columns md_communes_columns = MD_COLS_INIT(
    {
        .name  = "name_kh",
        .label = "Khmer Name",
        .flags = COL_TYPE_TEXT
    }, {
        .name  = "name_en",
        .label = "English Name",
        .flags = COL_TYPE_TEXT
    }
);

static bool create_commune(db_t *db, const char *id,
                           String_View *values, size_t count)
{
    if (count < comm_fields.count) return false;
    static const char q[] =
        "INSERT INTO communes (id, comm_id, name_kh, name_en, district_id) "
        "VALUES (?, ?, ?, ?, ?);";
    return sql_exec(db, q, SQL_SV(sv_from_cstr(id)),
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(values[3]));
}

static bool update_commune(db_t *db, String_View *values, size_t count,
                           String_View id)
{
    if (count < comm_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE communes SET "
                         "comm_id = COALESCE(NULLIF(?, ''), comm_id), "
                         "name_kh = COALESCE(NULLIF(?, ''), name_kh), "
                         "name_en = COALESCE(NULLIF(?, ''), name_en), "
                         "district_id = COALESCE(NULLIF(?, ''), district_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE communes SET "
                         "comm_id = COALESCE(NULLIF(?, ''), comm_id), "
                         "name_kh = COALESCE(NULLIF(?, ''), name_kh), "
                         "name_en = COALESCE(NULLIF(?, ''), name_en), "
                         "district_id = COALESCE(NULLIF(?, ''), district_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE communes SET "
                         "comm_id = COALESCE(NULLIF($1, ''), comm_id), "
                         "name_kh = COALESCE(NULLIF($2, ''), name_kh), "
                         "name_en = COALESCE(NULLIF($3, ''), name_en), "
                         "district_id = COALESCE(NULLIF($4, ''), district_id) "
                         "WHERE id = $5;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        SQL_SV(values[3]),
        SQL_SV(id));
}

static bool soft_delete_commune(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE communes "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE communes SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE communes SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_commune(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE communes SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE communes SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE communes SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_communes(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table       = "communes",
        .title       = "Communes",
        .id_column   = "id",
        .crud_path   = "/pos/communes",
        .cols        = MD_COLS(
            { .name = "name_kh", .label = "Khmer Name",   .flags = COL_TYPE_TEXT },
            { .name = "name_en", .label = "English Name", .flags = COL_TYPE_TEXT },
            { .name = "comm_id", .label = "Code",         .flags = COL_TYPE_TEXT | MD_COL_FORM_ONLY },
            MD_FK("district_id", "District", "districts", "name_kh",
                  COL_TYPE_FK_SELECT | MD_COL_FORM_ONLY),
        ),
        .soft_delete = 1,
    };
    serve_master_child(sc, &config);
}

SERVE_GEO_CREATE(pos_communes, commune, comm_fields)
SERVE_GEO_UPDATE(pos_communes, commune, comm_fields)
SERVE_GEO_SOFT_DELETE(pos_communes, commune)

// ---- /pos/villages (read_only catalog) ----------------------------------
// 14,858 seeded rows: browse + search the windowed list only, the module
// registers the GET route alone (same contract as /pos/dictionaries).

MD_Columns md_villages_columns = MD_COLS_INIT(
    {
        .name     = "name_kh",
        .label    = "Khmer Name",
        .flags = COL_TYPE_TEXT
    }, {
        .name     = "name_en",
        .label    = "English Name",
        .flags = COL_TYPE_TEXT
    }
);

void serve_pos_villages(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table        = "villages",
        .title        = "Villages",
        .id_column    = "id",
        .crud_path    = "/pos/villages",
        .cols         = md_villages_columns,
        .read_only    = 1,
    };
    serve_master_child(sc, &config);
}

// =========================================================================
// Unified Geo Master View
// =========================================================================
void serve_pos_geo_workspace(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "v_geo_hierarchy",
        .title          = "Geo Locations",
        .id_column      = "id",
        .crud_path      = "/pos/villages",
        .cols           = MD_COLS(
            {.name = "province_name", .label = "Province", .flags = COL_TYPE_TEXT,},
            {.name = "district_name", .label = "District", .flags = COL_TYPE_TEXT,},
            {.name = "commune_name",  .label = "Commune",  .flags = COL_TYPE_TEXT,},
            {.name = "village_name",  .label = "Village",  .flags = COL_TYPE_TEXT,},
            {.name = "village_code",  .label = "Code",     .flags = COL_TYPE_TEXT,},
        ),
        .soft_delete    = 1,
        .read_only      = 1,
        .children       = NULL,
        .children_count = 0,
    };
    serve_master_child(sc, &config);
}

// =========================================================================
// Geo cascade: province -> district -> commune -> village
// =========================================================================
// A person lives in ONE village, but choosing it means walking down three
// levels. Rendering all 14,858 villages into one <select> costs ~870 KB of
// HTML and makes the browser lay out every option; the cascade keeps the
// widest list at 48 (the largest commune) and the typical one at ~9.
//
// The two data sources are split by size on purpose:
//   * the ANCESTORS (44 + 227 + 1,712 rows) embed once per form as compact
//     JSON, so province/district/commune filtering is instant, no round-trip;
//   * VILLAGES (14,858) are fetched per chosen commune from
//     serve_geo_villages_options below - one small response.
// The three ancestor selects are UI-only navigation: they are never
// posted. The form still carries exactly one field, village_id.

// Minimal JSON string escape. Khmer names are plain UTF-8 and need no
// escaping, but a name could still carry a quote or a backslash.
static void geo_json_str(String_Builder *sb, const char *s) {
    sb_append_cstr(sb, "\"");
    for (const char *p = s ? s : ""; *p; ++p) {
        if (*p == '"' || *p == '\\') {
            char esc[2] = { '\\', *p };
            sb_append_buf(sb, esc, 2);
        } else if ((unsigned char)*p < 0x20) {
            char esc[8];
            int n = snprintf(esc, sizeof esc, "\\u%04x", *p);
            sb_append_buf(sb, esc, (size_t)n);
        } else {
            sb_append_buf(sb, p, 1);
        }
    }
    sb_append_cstr(sb, "\"");
}

// One level as [["<id>","<parent_id>","<name_kh>"], ...]. A NULL
// parent_col emits "" so every row stays a 3-tuple.
static bool geo_cascade_level(db_t *db, String_Builder *sb,
                              const char *table, const char *parent_col) {
    char *sql = temp_sprintf(
        "SELECT id, %s, name_kh FROM %s WHERE deleted_at IS NULL "
        "ORDER BY id ASC;", parent_col ? parent_col : "''", table);
    sql_stmt stmt = {0};
    if (!sql_prepare(db, sql, &stmt)) return false;
    sb_append_cstr(sb, "[");
    Sql_Step ret;
    bool first = true, ok = true;
    for (ret = sql_step(&stmt); ret == SQL_ROW; ret = sql_step(&stmt)) {
        if (!first) sb_append_cstr(sb, ",");
        first = false;
        sb_append_cstr(sb, "[");
        geo_json_str(sb, sql_column_text(&stmt, 0));
        sb_append_cstr(sb, ",");
        geo_json_str(sb, sql_column_text(&stmt, 1));
        sb_append_cstr(sb, ",");
        geo_json_str(sb, sql_column_text(&stmt, 2));
        sb_append_cstr(sb, "]");
    }
    if (ret != SQL_DONE) ok = false;
    sql_finalize(&stmt);
    sb_append_cstr(sb, "]");
    return ok;
}

/* Compact dataset for GeoCascade.js. Returns NULL if any query fails so a
 * caller can fall back to the plain single-select markup. */
/* The villages already chosen on THIS page, as {"<village_id>":"<commune_id>"}.
 * The ancestor arrays cover provinces/districts/communes only - shipping all
 * 14,858 villages would cost ~870 KB - so an edit form has no way to walk a
 * stored village back up to its province on its own. Twenty rows need at most
 * twenty tiny lookups, done here in one pass. */
static bool geo_cascade_chosen(db_t *db, String_Builder *sb,
                               const MD_MasterRows *rows,
                               const MD_MasterConfig *config)
{
    size_t leaf_ci = config->cols.count;
    for (size_t ci = 0; ci < config->cols.count; ++ci) {
        if (md_col_fk_cascade(&config->cols.items[ci])) {
            leaf_ci = ci;
            break;
        }
    }
    if (leaf_ci == config->cols.count) {
        sb_append_cstr(sb, "{}");
        return true;
    }
    size_t slot = md_col_slot(config->cols.items, leaf_ci);

    sb_append_cstr(sb, "{");
    bool first = true, ok = true;
    for (size_t ri = 0; ri < rows->count && ok; ++ri) {
        const char *vill = rows->items[ri].values[slot];
        if (!vill || !*vill) continue;
        sql_stmt stmt = {0};
        if (!sql_prepare(db, "SELECT commune_id FROM villages WHERE id = ?;",
                         &stmt)) return false;
        bool bound = sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(vill)));
        Sql_Step ret = bound ? sql_step(&stmt) : SQL_ERROR;
        if (ret == SQL_ROW) {
            if (!first) sb_append_cstr(sb, ",");
            first = false;
            geo_json_str(sb, vill);   /* quotes + escapes the key too */
            sb_append_cstr(sb, ":");
            geo_json_str(sb, sql_column_text(&stmt, 0));
        } else if (ret != SQL_DONE) {
            ok = false;
        }
        sql_finalize(&stmt);
    }
    sb_append_cstr(sb, "}");
    return ok;
}

const char *md_cascade_json(db_t *db, const MD_MasterRows *rows,
                            const MD_MasterConfig *config) {
    if (!db) return NULL;
    String_Builder sb = {0};
    bool ok = true;
    sb_append_cstr(&sb, "{\"p\":");
    ok = ok && geo_cascade_level(db, &sb, "provinces", NULL);
    sb_append_cstr(&sb, ",\"d\":");
    ok = ok && geo_cascade_level(db, &sb, "districts", "province_id");
    sb_append_cstr(&sb, ",\"c\":");
    ok = ok && geo_cascade_level(db, &sb, "communes", "district_id");
    sb_append_cstr(&sb, ",\"s\":");
    ok = ok && (rows != NULL) && (config != NULL)
           && geo_cascade_chosen(db, &sb, rows, config);
    sb_append_cstr(&sb, "}");
    if (!ok) { sb_free(sb); return NULL; }
    sb_append_null(&sb);
    // Copy OUT before sb_free(): temp_strdup() must not read sb.items after
    // free - the chunk goes to the allocator's freelist and its first bytes
    // become a heap pointer (nondeterministic garbage in data-geo-data).
    const char *ret;
    if (sb.items) ret = temp_strdup(sb.items);
    else ret = "{\"p\":[],\"d\":[],\"c\":[],\"s\":{}}";
    sb_free(sb);
    return ret;
}

static bool geo_cascade_chosen_one(db_t *db, String_Builder *sb,
                                   const char *village_id)
{
    sb_append_cstr(sb, "{");
    if (village_id && village_id[0]) {
        sql_stmt stmt = {0};
        if (!sql_prepare(db, "SELECT commune_id FROM villages WHERE id = ?;",
                         &stmt)) {
            return false;
        }
        bool bound = sql_bind(&stmt, 1, SQL_SV(sv_from_cstr(village_id)));
        Sql_Step ret = bound ? sql_step(&stmt) : SQL_ERROR;
        if (ret == SQL_ROW) {
            geo_json_str(sb, village_id);
            sb_append_cstr(sb, ":");
            geo_json_str(sb, sql_column_text(&stmt, 0));
        } else if (ret != SQL_DONE) {
            sql_finalize(&stmt);
            return false;
        }
        sql_finalize(&stmt);
    }
    sb_append_cstr(sb, "}");
    return true;
}

const char *geo_cascade_json_for_village(db_t *db, const char *village_id) {
    if (!db) return NULL;
    String_Builder sb = {0};
    bool ok = true;
    sb_append_cstr(&sb, "{\"p\":");
    ok = ok && geo_cascade_level(db, &sb, "provinces", NULL);
    sb_append_cstr(&sb, ",\"d\":");
    ok = ok && geo_cascade_level(db, &sb, "districts", "province_id");
    sb_append_cstr(&sb, ",\"c\":");
    ok = ok && geo_cascade_level(db, &sb, "communes", "district_id");
    sb_append_cstr(&sb, ",\"s\":");
    ok = ok && geo_cascade_chosen_one(db, &sb, village_id);
    sb_append_cstr(&sb, "}");
    if (!ok) {
        sb_free(sb);
        return NULL;
    }
    sb_append_null(&sb);
    const char *ret;
    if (sb.items) ret = temp_strdup(sb.items);
    else ret = "{\"p\":[],\"d\":[],\"c\":[],\"s\":{}}";
    sb_free(sb);
    return ret;
}

/* GET /geo/villages?commune=<id> -- the lazy half of the cascade. Answers
 * bare <option> lines for one commune so the caller drops them straight
 * into the village select. A missing or over-long commune answers an empty
 * list rather than an error: a half-built form just shows no villages. */
void serve_geo_villages_options(Serve_Context *sc) {
    String_View commune = sv_from_cstr("");
    form_find(sc->query_string, "commune", &commune);
    if (commune.count == 0 || commune.count > 32) {
        http_render_response(sc, 200, "text/html; charset=utf-8",
                             sv_from_cstr(""));
        return;
    }
    db_t *db = db_acquire_mode(DB_GEO, DB_ACCESS_RW);
    if (!db) { serve_error(sc, 500); return; }

    String_Builder sb = {0};
    sql_stmt stmt = {0};
    // Bound, never interpolated: the commune id comes off the URL.
    if (!sql_prepare(db, "SELECT id, name_kh FROM villages "
                         "WHERE commune_id = ? AND deleted_at IS NULL "
                         "ORDER BY name_kh ASC;", &stmt)) {
        db_release(db);
        serve_error(sc, 500);
        return;
    }
    bool bound = sql_bind(&stmt, 1, SQL_SV(commune));
    Sql_Step ret = bound ? sql_step(&stmt) : SQL_ERROR;
    for (; ret == SQL_ROW; ret = sql_step(&stmt)) {
        sb_append_cstr(&sb, "<option value=\"");
        sb_append_html_escaped(&sb, sql_column_text(&stmt, 0));
        sb_append_cstr(&sb, "\">");
        sb_append_html_escaped(&sb, sql_column_text(&stmt, 1));
        sb_append_cstr(&sb, "</option>\n");
    }
    sql_finalize(&stmt);
    db_release(db);
    if (!bound) { sb_free(sb); serve_error(sc, 500); return; }
    http_render_response(sc, 200, "text/html; charset=utf-8", sb_to_sv(sb));
    sb_free(sb);
}

/* Phase 7: validate a village_id foreign key against the isolated geo DB. */
bool geo_village_valid(String_View id) {
    if (!id.data || id.count == 0) return true;
    db_t *gdb = db_acquire_mode(DB_GEO, DB_ACCESS_RW);
    if (!gdb) return false;
    sql_stmt st = {0};
    bool ok = sql_prepare_bind(gdb,
            "SELECT 1 FROM villages WHERE id = ? AND deleted_at IS NULL LIMIT 1;",
            &st, SQL_SV(id))
           && sql_step(&st) == SQL_ROW;
    sql_finalize(&st);
    db_release(gdb);
    return ok;
}
