#include "shifts.h"

#include <string.h>

#include "src/auth/auth.h"
#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/http/utils.h"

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

MD_Column md_shifts_columns[] = {
    MD_FK("org_unit_id", "Branch", "org_units", "ou_name", COL_TYPE_FK_SELECT),
    MD_FK("staff_id", "Staff", "staff", "staff_code", COL_TYPE_FK_SELECT),
    MD_FIELD("status", "Status", COL_TYPE_TEXT),
    MD_STACK("Cash",
        MD_FIELD("opening_khr", "Opening (KHR)", COL_TYPE_NUM),
        MD_FIELD("opening_usd_cents", "Opening (USD cents)", COL_TYPE_NUM | MD_COL_NULLABLE)
    ),
    MD_FIELD("notes", "Notes", COL_TYPE_TEXTAREA | MD_COL_NULLABLE),
};
const size_t md_shifts_columns_count = ARRAY_LEN(md_shifts_columns);

// Shift as a child tab under /pos/staff: staff_id is the fk_column
// (query string), so it is not a column here.
MD_Column md_shifts_child_columns[] = {
    { .name = "org_unit_id", .label = "Org", .flags = COL_TYPE_FK_SELECT,
 .fk_table = "org_units", .fk_label = "ou_name" },
    { .name = "status", .label = "Status", .flags = COL_TYPE_TEXT },
    MD_STACK("Cash",
        MD_FIELD("opening_khr", "Opening (KHR)", COL_TYPE_NUM),
        MD_FIELD("opening_usd_cents", "Opening (USD cents)", COL_TYPE_NUM | MD_COL_NULLABLE)
    ),
    { .name = "notes", .label = "Notes", .flags = COL_TYPE_TEXT | MD_COL_NULLABLE },
};
const size_t md_shifts_child_columns_count = ARRAY_LEN(md_shifts_child_columns);

// DB mutations only -- list loading lives in the master_child engine.
static bool create_cash_shift(db_t *db, String_View *fields, size_t count) {
    if (count < 6) return false;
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
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))     return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(fields[0])))   return_defer(false); // org
    if (!sql_bind(&stmt, 2, sql_fgsv(fields[2]))) return_defer(false); // staff (opt)
    String_View status = fields[1].count ? fields[1] : sv_from_cstr("OPEN");
    if (!sql_bind(&stmt, 3, SQL_SV(status)))      return_defer(false); // status
    if (!sql_bind(&stmt, 4, sql_fgsv(fields[3]))) return_defer(false); // closed_at
    if (!sql_bind(&stmt, 5, sql_num(fields[4])))  return_defer(false); // opening khr
    if (!sql_bind(&stmt, 6, sql_num(fields[5])))  return_defer(false); // opening usd cents
    if (!sql_bind(&stmt, 7, sql_fgsv(fields[6]))) return_defer(false); // notes
    if (!sql_final_step(&stmt))                   return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

static bool update_cash_shift(db_t *db, String_View *fields, size_t count,
                              String_View id)
{
    if (count < 6) return false;

    // C-side Segregation of Duties (trg_pos_shifts_sod mirrored here: the
    // mysql/postgres dialects carry no triggers). Approving or locking a
    // shift needs the reviewer's own staff row, and the reviewer can never
    // be the shift's own cashier - the form carries no reviewed_by column,
    // so the signed-in staff member is stamped as the reviewer below.
    String_View new_status = fields[1];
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
        String_View cashier = fields[2];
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
                         "opening_khr = COALESCE(NULLIF(?, ''), opening_khr), "
                         "opening_usd_cents = COALESCE(NULLIF(?, ''), "
                         "opening_usd_cents), "
                         "notes = COALESCE(NULLIF(?, ''), notes), "
                         "reviewed_by_staff_id = COALESCE(NULLIF(?, ''), "
                         "reviewed_by_staff_id) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE pos_shifts SET "
                         "org_unit_id = COALESCE(NULLIF(?, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF(?, ''), staff_id), "
                         "status = COALESCE(NULLIF(?, ''), status), "
                         "closed_at = COALESCE(NULLIF(?, ''), closed_at), "
                         "opening_khr = COALESCE(NULLIF(?, ''), opening_khr), "
                         "opening_usd_cents = COALESCE(NULLIF(?, ''), "
                         "opening_usd_cents), "
                         "notes = COALESCE(NULLIF(?, ''), notes), "
                         "reviewed_by_staff_id = COALESCE(NULLIF(?, ''), "
                         "reviewed_by_staff_id) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE pos_shifts SET "
                         "org_unit_id = COALESCE(NULLIF($1, ''), org_unit_id), "
                         "staff_id = COALESCE(NULLIF($2, ''), staff_id), "
                         "status = COALESCE(NULLIF($3, ''), status), "
                         "closed_at = COALESCE(NULLIF($4, ''), closed_at), "
                         "opening_khr = COALESCE(NULLIF($5, ''), opening_khr), "
                         "opening_usd_cents = COALESCE(NULLIF($6, ''), "
                         "opening_usd_cents), "
                         "notes = COALESCE(NULLIF($7, ''), notes), "
                         "reviewed_by_staff_id = COALESCE(NULLIF($8, ''), "
                         "reviewed_by_staff_id) "
                         "WHERE id = $9;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt)) return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(fields[0]))) return_defer(false);  // org
    if (!sql_bind(&stmt, 2, SQL_SV(fields[2]))) return_defer(false);  // staff
    if (!sql_bind(&stmt, 3, SQL_SV(fields[1]))) return_defer(false);  // status
    if (!sql_bind(&stmt, 4, SQL_SV(fields[3]))) return_defer(false);  // closed
    if (!sql_bind(&stmt, 5, SQL_SV(fields[4]))) return_defer(false);  // opening khr
    if (!sql_bind(&stmt, 6, SQL_SV(fields[5]))) return_defer(false);  // opening usd
    if (!sql_bind(&stmt, 7, SQL_SV(fields[6]))) return_defer(false);  // notes
    // "" keeps the stored reviewer (see the SoD check above); a passing
    // approval stamps the signed-in staff member.
    if (!sql_bind(&stmt, 8, SQL_SV(reviewer))) return_defer(false);
    if (!sql_bind(&stmt, 9, SQL_SV(id)))       return_defer(false);
    if (!sql_final_step(&stmt))                return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

// pos_shifts has no deleted_at (financial history): no soft_delete/restore.

void serve_pos_shifts(Serve_Context *sc) {
    MD_MasterConfig config = {
        .table          = "pos_shifts",
        .title          = "Shifts",
        .id_column      = "id",
        .crud_path      = "/pos/shifts",
        .columns        = md_shifts_columns,
        .column_count   = md_shifts_columns_count,
        .soft_delete    = 0,
        .no_delete      = 1,
        // Deep link from the dashboard queue: unapproved shifts
        .flag_params    = (const char *const[]){ "status", NULL },
        .flag_where     = (const char *const[]){ "status = '{v}'", NULL },
    };
    serve_master_child(sc, &config);
}

static const char *shf_fields[] = { "org_unit_id", "status" };
// staff_id is an opt: the /pos/shifts master form carries it in the body,
// the /pos/staff child form passes it in the query string.
static const char *shf_opt_fields[] = {
    "staff_id", "closed_at", "opening_khr", "opening_usd_cents", "notes",
};
SERVE_CREATE(pos_shifts, cash_shift, shf_fields, shf_opt_fields)
SERVE_UPDATE(pos_shifts, cash_shift, shf_fields, shf_opt_fields)
