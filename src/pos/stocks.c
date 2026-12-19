#include "stocks.h"

#include <stdlib.h>
#include <string.h>

#include "third_party/nob/nob.h"
#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/stock_flow.h"
#include "src/pos/stock_csv.h"
#include "src/core/audit.h"
#include "src/http/utils.h"

static const Sql_Fields stk_fields = SQL_FIELDS_INIT(
    { "org_unit_id",         SQLF_TEXT },
    { "variant_id",          SQLF_NULL_EMPTY },
    { "quantity_milli",      SQLF_TEXT },
    { "min_threshold_milli", FLD_OPT|SQLF_INT0 },
    { "max_threshold_milli", FLD_OPT|SQLF_INT0 },
    { "product_id",          FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// /pos/stocks: inventory master (product/org/variant FKs + qty + range
// cell) with stock_ledger as the child tab. Rows are also created as a
// child of /pos/products (product_id rides the query string there).
//
// Quantity is never written directly: create posts an OPENING movement
// and update posts an ADJUST delta through stock_move() (one write
// funnel - wiki/finance.md 4.1), so every quantity change carries its
// ledger row, alert and journal in the same transaction.
// =========================================================================

static bool create_pos_stock(db_t *db, const char *id,
                             String_View *values, size_t count)
{
    if (count < stk_fields.count) return false;
    long long qty = 0;
    if (values[2].count != 0) {
        qty = atoll(temp_sprintf("%.*s", (int) values[2].count, values[2].data));
    }
    static const char q[] = "INSERT INTO inventory_stocks "
                         "(id, org_unit_id, variant_id, quantity_milli, "
                         "min_threshold_milli, max_threshold_milli, product_id) "
                         "VALUES (?, ?, ?, 0, ?, ?, ?);";
    if (!sql_exec(db, q, SQL_SV(sv_from_cstr(id)),
        sql_field_val(&stk_fields.items[0], values[0]),
        sql_field_val(&stk_fields.items[1], values[1]),
        sql_field_val(&stk_fields.items[3], values[3]),
        sql_field_val(&stk_fields.items[4], values[4]),
        sql_field_val(&stk_fields.items[5], values[5]))) {
        return false;
    }
    if (qty != 0) {
        char err[192] = {0};
        if (!stock_move(db, id, qty, "OPENING", NULL, 0, NULL, NULL,
                        NULL, err, sizeof err)) {
            nob_log(NOB_ERROR, "stock create: %s", err);
            return false;
        }
    }
    return true;
}

// product_id IS updated here (master edit may move a stock to another
// product); the products-page child edit form does not carry it, so
// COALESCE keeps the stored fk.
static bool update_pos_stock(db_t *db, String_View *values, size_t count,
                             String_View id)
{
    if (count < stk_fields.count) return false;
    long long want = 0, have = 0;
    bool qty_touched = values[2].count > 0;
    if (qty_touched) {
        want = atoll(temp_sprintf("%.*s", (int) values[2].count,
                                  values[2].data));
        static const char *const rd[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT quantity_milli FROM inventory_stocks WHERE id = ?;",
            [SQL_MYSQL]    = "SELECT quantity_milli FROM inventory_stocks WHERE id = ?;",
            [SQL_POSTGRES] = "SELECT quantity_milli FROM inventory_stocks WHERE id = $1;",
        };
        sql_stmt rd_st = {0};
        bool got = false;
        if (sql_prepare_bind(db, rd[db->lang], &rd_st, SQL_SV(id))) {
            if (sql_step(&rd_st) == SQL_ROW) {
                const char *qval = sql_col_text(&rd_st, 0);
                if (qval) have = atoll(qval);
                got = true;
            }
            sql_finalize(&rd_st);
        }
        if (!got) return false;
    }

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE inventory_stocks SET "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "variant_id = COALESCE(NULLIF(?, ''), variant_id), "
                         "min_threshold_milli = COALESCE(?, min_threshold_milli), "
                         "max_threshold_milli = COALESCE(?, max_threshold_milli), "
                         "product_id = COALESCE(NULLIF(?, ''), product_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE inventory_stocks SET "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "variant_id = COALESCE(NULLIF(?, ''), variant_id), "
                         "min_threshold_milli = COALESCE(?, min_threshold_milli), "
                         "max_threshold_milli = COALESCE(?, max_threshold_milli), "
                         "product_id = COALESCE(NULLIF(?, ''), product_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE inventory_stocks SET "
                         "org_unit_id = COALESCE(NULLIF($1, ''), org_unit_id), "
                         "variant_id = COALESCE(NULLIF($2, ''), variant_id), "
                         "min_threshold_milli = COALESCE($3, min_threshold_milli), "
                         "max_threshold_milli = COALESCE($4, max_threshold_milli), "
                         "product_id = COALESCE(NULLIF($5, ''), product_id) "
                         "WHERE id = $6;",
    };
    // trg_upd_stocks (Phase 5 -> C): every row edit bumps updated_at.
    static const char *const ua[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE inventory_stocks SET updated_at = "
                         "strftime('%Y-%m-%dT%H:%M:%fZ', 'now') WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE inventory_stocks SET updated_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE inventory_stocks SET updated_at = now() WHERE id = $1;",
    };
    if (!sql_exec(db, ua[db->lang], SQL_SV(id))) return false;

    if (!sql_exec(db, q[db->lang],
            SQL_SV(values[0]), SQL_SV(values[1]),
            sql_null_or_int(values[3]), sql_null_or_int(values[4]),
            SQL_SV(values[5]), SQL_SV(id))) {
        return false;
    }
    if (qty_touched && want != have) {
        char err[192] = {0};
        if (!stock_move(db, temp_sprintf("%.*s", (int) id.count, id.data),
                        want - have, "ADJUST", NULL, 0, NULL, NULL, NULL,
                        err, sizeof err)) {
            nob_log(NOB_ERROR, "stock adjust: %s", err);
            return false;
        }
    }
    return true;
}

static bool soft_delete_pos_stock(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE inventory_stocks "
                         "SET deleted_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now') "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE inventory_stocks "
                         "SET deleted_at = UTC_TIMESTAMP() WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE inventory_stocks "
                         "SET deleted_at = now() WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

static bool restore_pos_stock(db_t *db, String_View id) {
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE inventory_stocks "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE inventory_stocks "
                         "SET deleted_at = NULL WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE inventory_stocks "
                         "SET deleted_at = NULL WHERE id = $1;",
    };
    return sql_exec(db, q[db->lang], SQL_SV(id));
}

void serve_pos_stocks(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "stock_ledger",
            .title        = "Ledger",
            .fk_column    = "stock_id",
            .id_column    = "id",
            .crud_path    = "/pos/ledger",
            .cols      = MD_COLS(
                { .name = "reference_type",      .label = "Type",    .flags = COL_TYPE_TEXT },
                { .name = "reference_id",        .label = "Ref",     .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
                { .name = "qty_change_milli",    .label = "Change",  .flags = COL_TYPE_NUM },
                { .name = "balance_after_milli", .label = "Balance", .flags = COL_TYPE_NUM }
            ),
            // stock_ledger is append-only history (no deleted_at).
            .soft_delete  = 0,
            .no_delete    = 1,
        },
    };
    MD_MasterConfig config = {
        .table          = "inventory_stocks",
        .title          = "Stock",
        .id_column      = "id",
        .crud_path      = "/pos/stocks",
        .cols           = MD_COLS(
            MD_FK("product_id", "Product", "products", "name", COL_TYPE_FK_SELECT),
            MD_FK("org_unit_id", "Location", "org_units", "ou_name", COL_TYPE_FK_SELECT),
            MD_FK("variant_id", "Variant", "product_variants", "variant_name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
            MD_FIELD("quantity_milli", "In Stock", COL_TYPE_NUM),
            MD_STACK("Thresholds",
                MD_FIELD("min_threshold_milli", "Min Alert", COL_TYPE_NUM),
                MD_FIELD("max_threshold_milli", "Max Stock", COL_TYPE_NUM)
            ),
        ),
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
        // CSV export/import bar (wiki/finance.md 4.1)
        .toolbar_html   = POS_STOCKS_TOOLBAR,
        // Deep links from the dashboard queue (wiki/finance.md 4.4)
        .flag_params    = (const char *const[]) { "below_min", "out", NULL },
        .flag_where     = (const char *const[]) {
            "quantity_milli <= min_threshold_milli",
            "quantity_milli <= 0",
            NULL
        },
    };
    serve_master_child(sc, &config);
}

SERVE_CREATE(pos_stocks, pos_stock, stk_fields)
SERVE_UPDATE(pos_stocks, pos_stock, stk_fields)
SERVE_SOFT_DELETE(pos_stocks, pos_stock)
