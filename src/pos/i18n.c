#include "i18n.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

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
static bool create_language(db_t *db, String_View *values, size_t count) {
    if (count < lng_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO languages (code, name, is_default, "
                         "is_active) VALUES (?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO languages (code, name, is_default, "
                         "is_active) VALUES (?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO languages (code, name, is_default, "
                         "is_active) VALUES ($1, $2, $3, $4);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&lng_fields.items[LNG_CODE], values[0]),
        sql_field_val(&lng_fields.items[LNG_NAME], values[1]),
        sql_field_val(&lng_fields.items[LNG_IS_DEFAULT], values[2]),
        sql_field_val(&lng_fields.items[LNG_IS_ACTIVE], values[3]));
}

static bool update_language(db_t *db, String_View *values, size_t count,
                            String_View id)
{
    if (count < lng_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE languages SET "
                         "code = COALESCE(NULLIF(?, ''), code), "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "is_default = COALESCE(?, is_default), "
                         "is_active = COALESCE(?, is_active) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE languages SET "
                         "code = COALESCE(NULLIF(?, ''), code), "
                         "name = COALESCE(NULLIF(?, ''), name), "
                         "is_default = COALESCE(?, is_default), "
                         "is_active = COALESCE(?, is_active) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE languages SET "
                         "code = COALESCE(NULLIF($1, ''), code), "
                         "name = COALESCE(NULLIF($2, ''), name), "
                         "is_default = COALESCE($3, is_default), "
                         "is_active = COALESCE($4, is_active) "
                         "WHERE id = $5;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        sql_null_or_int(values[LNG_IS_DEFAULT]),
        sql_null_or_int(values[LNG_IS_ACTIVE]),
        SQL_SV(id));
}

static bool soft_delete_language(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE languages "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE languages SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE languages SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static bool restore_language(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE languages SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE languages SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE languages SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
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
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_i18n, language, lng_fields)
SERVE_UPDATE(pos_i18n, language, lng_fields)
SERVE_SOFT_DELETE(pos_i18n, language)
