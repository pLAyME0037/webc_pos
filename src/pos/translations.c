#include "translations.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

enum {
    TRN_TRANS_KEY, TRN_TRANS_VALUE, TRN_LANGUAGE_ID, TRN_COUNT
};

static const Sql_Fields trn_fields = SQL_FIELDS_INIT(

    [TRN_TRANS_KEY] = { "trans_key", SQLF_TEXT },
    [TRN_TRANS_VALUE] = { "trans_value", SQLF_TEXT },
    [TRN_LANGUAGE_ID] = { "language_id", FLD_OPT|SQLF_NULL_EMPTY },

);



// =========================================================================
// translations rows: created/edited from the /pos/i18n Strings child tab
// (language_id rides the form's query string). UNIQUE(language_id,
// trans_key) -- a duplicate key fails loudly (500). The language never
// moves (child fk, query echo on update).
// =========================================================================

static bool create_translation(db_t *db, String_View *values, size_t count) {
    if (count < trn_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO translations "
                         "(language_id, trans_key, trans_value) "
                         "VALUES (?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO translations "
                         "(language_id, trans_key, trans_value) "
                         "VALUES (?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO translations "
                         "(language_id, trans_key, trans_value) "
                         "VALUES ($1, $2, $3);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&trn_fields.items[TRN_LANGUAGE_ID], values[2]),
        sql_field_val(&trn_fields.items[TRN_TRANS_KEY], values[0]),
        sql_field_val(&trn_fields.items[TRN_TRANS_VALUE], values[1]));
}

static bool update_translation(db_t *db, String_View *values, size_t count,
                               String_View id)
{
    if (count < trn_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE translations SET "
                         "trans_key = COALESCE(NULLIF(?, ''), trans_key), "
                         "trans_value = COALESCE(NULLIF(?, ''), trans_value) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE translations SET "
                         "trans_key = COALESCE(NULLIF(?, ''), trans_key), "
                         "trans_value = COALESCE(NULLIF(?, ''), trans_value) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE translations SET "
                         "trans_key = COALESCE(NULLIF($1, ''), trans_key), "
                         "trans_value = COALESCE(NULLIF($2, ''), trans_value) "
                         "WHERE id = $3;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(id));
}

static bool soft_delete_translation(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE translations "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE translations SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE translations SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_translation(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE translations SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE translations SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE translations SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

SERVE_CREATE(pos_translations, translation, trn_fields)
SERVE_UPDATE(pos_translations, translation, trn_fields)
SERVE_SOFT_DELETE(pos_translations, translation)
