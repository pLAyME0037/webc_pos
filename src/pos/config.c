#include "config.h"

#include <string.h>

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

enum { CFG_CONFIG_KEY, CFG_CONFIG_VALUE, CFG_JSON_PAYLOAD, CFG_IS_ENCRYPTED, CFG_COUNT };
static const Sql_Fields cfg_fields = SQL_FIELDS_INIT(
    { "config_key",   FLD_NONEMPTY|SQLF_TEXT },
    { "config_value", SQLF_NULL_EMPTY },
    { "json_payload", SQLF_NULL_EMPTY },
    { "is_encrypted", SQLF_INT0 },
);

// =========================================================================
// /pos/config: system_configs master-only. created_at is the
// real-but-unbound opt slot (SERVE_* needs a non-empty opt array under
// -pedantic); it rides its column default.
// =========================================================================

MD_Columns md_configs_columns = MD_COLS_INIT(
    {
        .name  = "config_key",
        .label = "Key",
        .flags = COL_TYPE_TEXT
    }, {
        .name  = "config_value",
        .label = "Value",
        .flags = COL_TYPE_TEXT | MD_COL_NULLABLE
    }, {
        .name  = "json_payload",
        .label = "JSON",
        .flags = COL_TYPE_TEXT | MD_COL_NULLABLE
    }, {
        .name  = "is_encrypted",
        .label = "Encrypted",
        .flags = COL_TYPE_NUM
    }, {
        .name  = "created_at",
        .label = "Since",
        .flags = COL_TYPE_DATE | MD_COL_COMPUTED
    },
);

// DB mutations only -- list loading lives in the master_child engine.
static bool create_system_config(db_t *db, String_View *values, size_t count) {
    if (count < CFG_COUNT) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO system_configs (config_key, "
                         "config_value, json_payload, is_encrypted) "
                         "VALUES (?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO system_configs (config_key, "
                         "config_value, json_payload, is_encrypted) "
                         "VALUES (?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO system_configs (config_key, "
                         "config_value, json_payload, is_encrypted) "
                         "VALUES ($1, $2, $3, $4);",
    };
    return sql_exec(db, q[db->lang],
        sql_field_val(&cfg_fields.items[CFG_CONFIG_KEY],   values[0]),
        sql_field_val(&cfg_fields.items[CFG_CONFIG_VALUE], values[1]),
        sql_field_val(&cfg_fields.items[CFG_JSON_PAYLOAD], values[2]),
        sql_field_val(&cfg_fields.items[CFG_IS_ENCRYPTED], values[3]));
}

static bool update_system_config(db_t *db, String_View *values, size_t count,
                                 String_View id)
{
    if (count < CFG_COUNT) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE system_configs SET "
                         "config_key = COALESCE(NULLIF(?, ''), config_key), "
                         "config_value = COALESCE(NULLIF(?, ''), config_value), "
                         "json_payload = COALESCE(NULLIF(?, ''), json_payload), "
                         "is_encrypted = COALESCE(?, is_encrypted) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE system_configs SET "
                         "config_key = COALESCE(NULLIF(?, ''), config_key), "
                         "config_value = COALESCE(NULLIF(?, ''), config_value), "
                         "json_payload = COALESCE(NULLIF(?, ''), json_payload), "
                         "is_encrypted = COALESCE(?, is_encrypted) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE system_configs SET "
                         "config_key = COALESCE(NULLIF($1, ''), config_key), "
                         "config_value = COALESCE(NULLIF($2, ''), config_value), "
                         "json_payload = COALESCE(NULLIF($3, ''), json_payload), "
                         "is_encrypted = COALESCE($4, is_encrypted) "
                         "WHERE id = $5;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]),
        SQL_SV(values[1]),
        SQL_SV(values[2]),
        sql_null_or_int(values[CFG_IS_ENCRYPTED]),
        SQL_SV(id));
}

static bool soft_delete_system_config(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE system_configs "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE system_configs SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE system_configs SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

static bool restore_system_config(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE system_configs SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE system_configs SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE system_configs SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(id));
}

void serve_pos_config(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table       = "system_configs",
        .title       = "Configs",
        .id_column   = "id",
        .crud_path   = "/pos/config",
        .cols        = md_configs_columns,
        .soft_delete = 1,
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_config, system_config, cfg_fields)
SERVE_UPDATE(pos_config, system_config, cfg_fields)
SERVE_SOFT_DELETE(pos_config, system_config)
