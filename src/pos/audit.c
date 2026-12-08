#include "audit.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

// =========================================================================
// /pos/audit: system blame tracker. read_only (mirrors /pos/finance); every
// admin mutation writes one row from core/audit.c with actor, role, request
// path, client IP, reason and before/after JSON. The per-column filter row
// (master_child's ?q_<col>= boxes) filters by actor, action, table, severity,
// source, path, reason and timestamp.
// =========================================================================

static MD_Column md_audit_columns[] = {
    // users.name (0003 GENERATED) so the row shows the person, not login.
    MD_FK("user_id", "User", "users", "name", COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_FIELD("actor_role", "Role", COL_TYPE_TEXT | MD_COL_NULLABLE),
    MD_FIELD("action", "Action", COL_TYPE_TEXT),
    MD_FIELD("table_name", "Table", COL_TYPE_TEXT),
    MD_FIELD("record_id", "Record", COL_TYPE_TEXT),
    MD_BADGE("Severity",
        MD_FIELD("severity", "Severity", COL_TYPE_TEXT)
    ),
    MD_FIELD("source", "Source", COL_TYPE_TEXT),
    MD_FIELD("ip", "IP", COL_TYPE_TEXT | MD_COL_NULLABLE),
    MD_FIELD("request_path", "Path", COL_TYPE_TEXT | MD_COL_NULLABLE),
    MD_FIELD("reason", "Reason", COL_TYPE_TEXT | MD_COL_NULLABLE),
    MD_DIFF("Before / After",
        MD_FIELD("old_values", "Before", COL_TYPE_TEXTAREA | MD_COL_NULLABLE),
        MD_FIELD("new_values", "After", COL_TYPE_TEXTAREA | MD_COL_NULLABLE)
    ),
    MD_FIELD("created_at", "Timestamp", COL_TYPE_DATE | MD_COL_COMPUTED),
};
static const size_t md_audit_columns_count = ARRAY_LEN(md_audit_columns);

void serve_pos_audit(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "audit_logs",
        .title          = "Audit",
        .id_column      = "id",
        .crud_path      = "/pos/audit",
        .columns        = md_audit_columns,
        .column_count   = md_audit_columns_count,
        .read_only      = 1,
        .soft_delete    = 1,
    };
    serve_master_child(sc, &config);
}
