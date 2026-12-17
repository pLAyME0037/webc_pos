#include "shifts.h"

#include <string.h>

#include "src/auth/auth.h"
#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields shf_fields = SQL_FIELDS_INIT(
    { "org_unit_id", SQLF_TEXT },
    { "status", SQLF_TEXT },
    { "staff_id", FLD_OPT|SQLF_NULL_EMPTY },
    { "closed_at", FLD_OPT|SQLF_NULL_EMPTY },
    { "opening_khr", FLD_OPT|SQLF_INT0 },
    { "opening_usd_cents", FLD_OPT|SQLF_INT0 },
    { "notes", FLD_OPT|SQLF_NULL_EMPTY },
);

// =========================================================================
// /pos/shifts: org/staff FKs + status + opening float cell + notes.
// pos_shifts (was `cash`): opening float is split by currency --
// opening_khr (integer riels) and opening_usd_cents (integer cents).
// There is no closing/expected pair on the schema: the shift closes into
// its status (OPEN -> SUBMITTED -> APPROVED -> LOCKED) and reviewed_by_
// staff_id records the reviewer. No deleted_at: shifts are financial
// history and are never soft-deleted.
// opened_at has a column default (binds never touch it); closed_at and
// the optional figures arrive as missing opts -> NULL/0 on create and
// keep their values on update. reviewed_by_staff_id/pos_rate_x100 are
// not form columns (schema defaults / later review steps).
// =========================================================================

// DB mutations only -- list loading lives in the master_child engine.
static bool create_cash_shift(db_t *db, String_View *values, size_t count) {
    if (count < shf_fields.count) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO pos_shifts "
                         "(org_unit_id, staff_id, status, closed_at, "
                          "opening_khr, opening_usd_cents, notes) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO pos_shifts "
                         "(org_unit_id, staff_id, status, closed_at, "
                          "opening_khr, opening_usd_cents, notes) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO pos_shifts "
                         "(org_unit_id, staff_id, status, closed_at, "
                          "opening_khr, opening_usd_cents, notes) "
                         "VALUES ($1, $2, $3, $4, $5, $6, $7);",
    };
    String_View status = sv_from_cstr("OPEN");
    if (values[1].count != 0) status = values[1];
    return sql_exec(db, q[db->lang],
        sql_field_val(&shf_fields.items[0], values[0]),
        sql_field_val(&shf_fields.items[2], values[2]),
        SQL_SV(status),
        sql_field_val(&shf_fields.items[3], values[3]),
        sql_field_val(&shf_fields.items[4], values[4]),
        sql_field_val(&shf_fields.items[5], values[5]),
        sql_field_val(&shf_fields.items[6], values[6]));
}

static bool update_cash_shift(db_t *db, String_View *values, size_t count,
                              String_View id)
{
    if (count < shf_fields.count) return false;

    // C-side Segregation of Duties (trg_pos_shifts_sod mirrored here: the
    // mysql/postgres dialects carry no triggers). Approving or locking a
    // shift needs the reviewer's own staff row, and the reviewer can never
    // be the shift's own cashier - the form carries no reviewed_by column,
    // so the signed-in staff member is stamped as the reviewer below.
    String_View new_status = values[1];
    bool approving = (new_status.count == 8
                      && memcmp(new_status.data, "APPROVED", 8) == 0)
                      || (new_status.count == 6
                      && memcmp(new_status.data, "LOCKED", 6) == 0);
    String_View reviewer = sv_from_cstr("");
    if (approving) {
        const Auth_User *au = auth_current_user();
        if (!au || !au->staff_id || !au->staff_id[0]) return false;
        reviewer = sv_from_cstr(au->staff_id);
        // The cashier under review: the form's staff_id when it changes,
        // otherwise the stored row.
        String_View cashier = values[2];
        if (!cashier.count) {
            static const char *const own_q[SQL_LANG_COUNT] = {
                [SQL_SQLITE]   = "SELECT staff_id FROM pos_shifts "
                                 "WHERE id = ?;",
                [SQL_MYSQL]    = "SELECT staff_id FROM pos_shifts "
                                 "WHERE id = ?;",
                [SQL_POSTGRES] = "SELECT staff_id FROM pos_shifts "
                                 "WHERE id = $1;",
            };
            sql_stmt st = {0};
            bool got = false;
            if (sql_prepare(db, own_q[db->lang], &st)
                && sql_bind(&st, 1, SQL_SV(id))
                && sql_step(&st) == SQL_ROW) {
                const char *s = sql_col_text(&st, 0);
                if (s) cashier = sv_from_cstr(s);
                got = true;
            }
            sql_finalize(&st);
            if (!got) return false;
        }
        if (cashier.count == reviewer.count
            && memcmp(cashier.data, reviewer.data, reviewer.count) == 0) {
            return false; // SoD: cannot approve your own shift
        }
    }
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE pos_shifts SET "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF(?, ''), staff_id), "
                         "status = COALESCE(NULLIF(?, ''), status), "
                         "closed_at = COALESCE(NULLIF(?, ''), closed_at), "
                         "opening_khr = COALESCE(?, opening_khr), "
                         "opening_usd_cents = COALESCE(?, opening_usd_cents), "
                         "notes = COALESCE(NULLIF(?, ''), notes), "
                         "reviewed_by_staff_id = COALESCE(NULLIF(?, ''), "
                         "reviewed_by_staff_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE pos_shifts SET "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF(?, ''), staff_id), "
                         "status = COALESCE(NULLIF(?, ''), status), "
                         "closed_at = COALESCE(NULLIF(?, ''), closed_at), "
                         "opening_khr = COALESCE(?, opening_khr), "
                         "opening_usd_cents = COALESCE(?, opening_usd_cents), "
                         "notes = COALESCE(NULLIF(?, ''), notes), "
                         "reviewed_by_staff_id = COALESCE(NULLIF(?, ''), "
                         "reviewed_by_staff_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE pos_shifts SET "
                         "org_unit_id = COALESCE(NULLIF($1, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF($2, ''), staff_id), "
                         "status = COALESCE(NULLIF($3, ''), status), "
                         "closed_at = COALESCE(NULLIF($4, ''), closed_at), "
                         "opening_khr = COALESCE($5, opening_khr), "
                         "opening_usd_cents = COALESCE($6, opening_usd_cents), "
                         "notes = COALESCE(NULLIF($7, ''), notes), "
                         "reviewed_by_staff_id = COALESCE(NULLIF($8, ''), "
                         "reviewed_by_staff_id) "
                         "WHERE id = $9;",
    };
    return sql_exec(db, q[db->lang],
        SQL_SV(values[0]), SQL_SV(values[2]), SQL_SV(values[1]),
        SQL_SV(values[3]), sql_null_or_int(values[4]),
        sql_null_or_int(values[5]), SQL_SV(values[6]),
        SQL_SV(reviewer), SQL_SV(id));
}

MD_Columns md_shifts_columns = MD_COLS_INIT(
    MD_FK("org_unit_id", "Branch", "org_units", "ou_name", COL_TYPE_FK_SELECT),
    MD_FK("staff_id", "Staff", "staff", "staff_code", COL_TYPE_FK_SELECT),
    MD_FIELD("status", "Status", COL_TYPE_TEXT),
    MD_STACK("Cash",
        MD_FIELD("opening_khr", "Opening (KHR)", COL_TYPE_NUM),
        MD_FIELD("opening_usd_cents", "Opening (USD cents)", COL_TYPE_NUM | MD_COL_NULLABLE)
    ),
    MD_FIELD("notes", "Notes", COL_TYPE_TEXTAREA | MD_COL_NULLABLE),
);

// Shift as a child tab under /pos/staff: staff_id is the fk_column
// (query string), so it is not a column here.
MD_Columns md_shifts_child_columns = MD_COLS_INIT(
    { .name = "org_unit_id", .label = "Org", .flags = COL_TYPE_FK_SELECT,
 .fk_table = "org_units", .fk_label = "ou_name" },
    { .name = "status", .label = "Status", .flags = COL_TYPE_TEXT },
    MD_STACK("Cash",
        MD_FIELD("opening_khr", "Opening (KHR)", COL_TYPE_NUM),
        MD_FIELD("opening_usd_cents", "Opening (USD cents)", COL_TYPE_NUM | MD_COL_NULLABLE)
    ),
    { .name = "notes", .label = "Notes", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
);

// pos_shifts has no deleted_at (financial history): no soft_delete/restore.
void serve_pos_shifts(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "pos_shifts",
        .title          = "Shifts",
        .id_column      = "id",
        .crud_path      = "/pos/shifts",
        .cols           = md_shifts_columns,
        .soft_delete    = 0,
        .no_delete      = 1,
        // Deep link from the dashboard queue: unapproved shifts
        .flag_params    = (const char *const[]){ "status", NULL },
        .flag_where     = (const char *const[]){ "status = '{v}'", NULL },
    };
    serve_master_child(sc, &config);
}

// staff_id is an opt: the /pos/shifts master form carries it in the body,
// the /pos/staff child form passes it in the query string.
SERVE_CREATE(pos_shifts, cash_shift, shf_fields)
SERVE_UPDATE(pos_shifts, cash_shift, shf_fields)
