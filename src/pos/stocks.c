#include "stocks.h"

#include <stdlib.h>
#include <string.h>

#include "third_party/nob/nob.h"
#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/pos/stock_flow.h"
#include "src/pos/stock_csv.h"
#include "src/core/audit.h"
#include "src/http/utils.h"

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

// Child tab shape for stock_ledger (view-local): a movement log entry.
static MD_Column md_pos_ledger_columns[] = {
    { .name = "reference_type", .label = "Type", .flags = COL_TYPE_TEXT },   // ORDER | PURCHASE | ADJUST | RETURN
    { .name = "reference_id", .label = "Ref", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
    { .name = "qty_change_milli", .label = "Change", .flags = COL_TYPE_NUM },
    { .name = "balance_after_milli", .label = "Balance", .flags = COL_TYPE_NUM },
};
static const size_t md_pos_ledger_columns_count = ARRAY_LEN(md_pos_ledger_columns);

static MD_Column md_stocks_columns[] = {
    MD_FK("product_id", "Product", "products", "name", COL_TYPE_FK_SELECT),
    MD_FK("org_unit_id", "Location", "org_units", "ou_name", COL_TYPE_FK_SELECT),
    MD_FK("variant_id", "Variant", "product_variants", "variant_name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_FIELD("quantity_milli", "In Stock", COL_TYPE_NUM),
    MD_STACK("Thresholds",
        MD_FIELD("min_threshold_milli", "Min Alert", COL_TYPE_NUM),
        MD_FIELD("max_threshold_milli", "Max Stock", COL_TYPE_NUM)
    ),
};
static const size_t md_stocks_columns_count = ARRAY_LEN(md_stocks_columns);


static bool create_pos_stock(db_t *db, String_View *fields, size_t count) {
    if (count < 6) return false;
    // Quantity enters as an OPENING movement below, so the row is born
    // with 0 and stock_move() writes quantity + ledger row together.
    long long qty = fields[2].count
        ? atoll(temp_sprintf("%.*s", (int) fields[2].count,
                             fields[2].data)) : 0;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO inventory_stocks "
                         "(org_unit_id, variant_id, quantity_milli, min_threshold_milli, "
                          "max_threshold_milli, product_id) VALUES (?, ?, 0, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO inventory_stocks "
                         "(org_unit_id, variant_id, quantity_milli, min_threshold_milli, "
                          "max_threshold_milli, product_id) VALUES (?, ?, 0, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO inventory_stocks "
                         "(org_unit_id, variant_id, quantity_milli, min_threshold_milli, "
                          "max_threshold_milli, product_id) VALUES ($1, $2, 0, $3, $4, $5);",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(fields[0])))  return_defer(false);   // org
    if (!sql_bind(&stmt, 2, sql_fgsv(fields[1])))  return_defer(false);   // variant
    if (!sql_bind(&stmt, 3, sql_num(fields[3]))) return_defer(false);   // min
    if (!sql_bind(&stmt, 4, sql_num(fields[4]))) return_defer(false);   // max
    if (!sql_bind(&stmt, 5, sql_fgsv(fields[5])))  return_defer(false);   // product
    if (!sql_final_step(&stmt))                  return_defer(false);
    if (qty != 0) {
        char *sid = audit_last_insert_id(db, "inventory_stocks");
        if (!sid) return_defer(false);
        char err[192] = {0};
        if (!stock_move(db, sid, qty, "OPENING", NULL, 0, NULL, NULL,
                        NULL, err, sizeof err)) {
            nob_log(NOB_ERROR, "stock create: %s", err);
            return_defer(false);
        }
    }
defer:
    sql_finalize(&stmt);
    return result;
}

// product_id IS updated here (master edit may move a stock to another
// product); the products-page child edit form does not carry it, so
// COALESCE keeps the stored fk.
static bool update_pos_stock(db_t *db, String_View *fields, size_t count,
                             String_View id)
{
    if (count < 6) return false;
    // Quantity never lands on the row directly: the form's quantity is a
    // target (empty field = leave alone), the live row is the truth, and
    // the difference moves through stock_move() as an ADJUST delta -
    // ledger row + alert + journal in one funnel (wiki/finance.md 4.1).
    // Thresholds/FKs stay a plain COALESCE UPDATE like every other field.
    long long want = 0, have = 0;
    bool qty_touched = fields[2].count > 0;
    if (qty_touched) {
        want = atoll(temp_sprintf("%.*s", (int) fields[2].count,
                                  fields[2].data));
        static const char *const rd[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT quantity_milli FROM inventory_stocks WHERE id = ?;",
            [SQL_MYSQL]    = "SELECT quantity_milli FROM inventory_stocks WHERE id = ?;",
            [SQL_POSTGRES] = "SELECT quantity_milli FROM inventory_stocks WHERE id = $1;",
        };
        sql_stmt rd_st = {0};
        bool got = false;
        if (sql_prepare(db, rd[db->lang], &rd_st)
            && sql_bind(&rd_st, 1, SQL_SV(id))
            && sql_step(&rd_st) == SQL_ROW) {
            const char *q = sql_col_text(&rd_st, 0);
            have = q ? atoll(q) : 0;
            got = true;
        }
        sql_finalize(&rd_st);
        if (!got) return false;
    }
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE inventory_stocks SET "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "variant_id = COALESCE(NULLIF(?, ''), variant_id), "
                         "min_threshold_milli = COALESCE(NULLIF(?, ''), min_threshold_milli), "
                         "max_threshold_milli = COALESCE(NULLIF(?, ''), max_threshold_milli), "
                         "product_id = COALESCE(NULLIF(?, ''), product_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE inventory_stocks SET "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "variant_id = COALESCE(NULLIF(?, ''), variant_id), "
                         "min_threshold_milli = COALESCE(NULLIF(?, ''), min_threshold_milli), "
                         "max_threshold_milli = COALESCE(NULLIF(?, ''), max_threshold_milli), "
                         "product_id = COALESCE(NULLIF(?, ''), product_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE inventory_stocks SET "
                         "org_unit_id = COALESCE(NULLIF($1, ''), org_unit_id), "
                         "variant_id = COALESCE(NULLIF($2, ''), variant_id), "
                         "min_threshold_milli = COALESCE(NULLIF($3, ''), min_threshold_milli), "
                         "max_threshold_milli = COALESCE(NULLIF($4, ''), max_threshold_milli), "
                         "product_id = COALESCE(NULLIF($5, ''), product_id) "
                         "WHERE id = $6;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(fields[0]))) return_defer(false);   // org
    if (!sql_bind(&stmt, 2, SQL_SV(fields[1]))) return_defer(false);   // variant
    if (!sql_bind(&stmt, 3, SQL_SV(fields[3]))) return_defer(false);   // min
    if (!sql_bind(&stmt, 4, SQL_SV(fields[4]))) return_defer(false);   // max
    if (!sql_bind(&stmt, 5, SQL_SV(fields[5]))) return_defer(false);   // product
    if (!sql_bind(&stmt, 6, SQL_SV(id)))         return_defer(false);
    if (!sql_final_step(&stmt))                  return_defer(false);
    if (qty_touched && want != have) {
        char err[192] = {0};
        if (!stock_move(db, temp_sprintf("%.*s", (int) id.count, id.data),
                        want - have, "ADJUST", NULL, 0, NULL, NULL, NULL,
                        err, sizeof err)) {
            nob_log(NOB_ERROR, "stock adjust: %s", err);
            return_defer(false);
        }
    }
defer:
    sql_finalize(&stmt);
    return result;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(id)))      return_defer(false);
    if (!sql_final_step(&stmt))               return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(id)))      return_defer(false);
    if (!sql_final_step(&stmt))               return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

void serve_pos_stocks(Serve_Context *sc) {
    MD_ChildTab children[] = {
        {
            .table        = "stock_ledger",
            .title        = "Ledger",
            .fk_column    = "stock_id",
            .id_column    = "id",
            .crud_path    = "/pos/ledger",
            .columns      = md_pos_ledger_columns,
            .column_count = md_pos_ledger_columns_count,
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
        .columns        = md_stocks_columns,
        .column_count   = md_stocks_columns_count,
        .children       = children,
        .children_count = ARRAY_LEN(children),
        .soft_delete    = 1,
        // CSV export/import bar (wiki/finance.md 4.1)
        .toolbar_html   = POS_STOCKS_TOOLBAR,
        // Deep links from the dashboard queue (wiki/finance.md 4.4)
        .flag_params    = (const char *const[]){ "below_min", "out", NULL },
        .flag_where     = (const char *const[]){
            "quantity_milli <= min_threshold_milli",
            "quantity_milli <= 0",
            NULL },
    };
    serve_master_child(sc, &config);
}

static const char *stk_fields[] = { "org_unit_id", "variant_id",
                                      "quantity_milli" };
static const char *stk_opt_fields[] = {
    "min_threshold_milli", "max_threshold_milli", "product_id",
};
SERVE_CREATE(pos_stocks, pos_stock, stk_fields, stk_opt_fields)
SERVE_UPDATE(pos_stocks, pos_stock, stk_fields, stk_opt_fields)
SERVE_SOFT_DELETE(pos_stocks, pos_stock)
