#include "finance.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

// =========================================================================
// /pos/finance: journal_entries headers, read_only (mirrors
// /pos/dictionaries). 0016_finance_core dropped financial_ledgers (legacy
// REAL dollars); the double-entry journal replaces it. entry_no/source are
// stack cells; no create form, edit/delete or restore buttons render and
// no write routes are registered.
// =========================================================================

static MD_Column md_finance_columns[] = {
    { .name = "org_unit_id", .label = "Org", .flags = COL_TYPE_FK_SELECT,
      .fk_table = "org_units", .fk_label = "ou_name" },
    { .name = "entry_no", .label = "Entry", .flags = COL_TYPE_TEXT },
    MD_STACK("Source",
        MD_FIELD("source_type", "Type", COL_TYPE_TEXT),  // POS_SALE | VENDOR_BILL | MANUAL_ADJ | ...
        MD_FIELD("status", "Status", COL_TYPE_TEXT)      // DRAFT | POSTED | REVERSED
    ),
    { .name = "entry_date", .label = "Date", .flags = COL_TYPE_TEXT },
    { .name = "description", .label = "Description", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
};
static const size_t md_finance_columns_count = ARRAY_LEN(md_finance_columns);

void serve_pos_finance(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "journal_entries",
        .title          = "Finance",
        .id_column      = "id",
        .crud_path      = "/pos/finance",
        .columns        = md_finance_columns,
        .column_count   = md_finance_columns_count,
        .read_only      = 1,
        .soft_delete    = 0,
        .no_delete      = 1,
    };
    serve_master_child(sc, &config);
}
