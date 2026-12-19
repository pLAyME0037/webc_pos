#include "payments.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/http/utils.h"

static const Sql_Fields pay_fields = SQL_FIELDS_INIT(
    { "applied_minor", SQLF_TEXT },
    { "payment_status", SQLF_TEXT },
    { "transaction_ref", SQLF_NULL_EMPTY },
    { "payment_method_dict_id", FLD_OPT|SQLF_NULL_EMPTY },
    { "raw_payload", FLD_OPT|SQLF_NULL_EMPTY },
    { "order_id", FLD_OPT },
);

// =========================================================================
// payments rows: created/edited from the /pos/orders Payments child tab
// (order_id rides the form's query string). raw_payload is not a form
// column (stays on its DEFAULT NULL).
//
// Phase 1 money: `amount` became applied_minor (integer minor units of the
// order's currency). The order supplies shift_id, received_by_staff_id
// (NOT NULL - the order's cashier), currency_code + fx_rate_x100, and
// base_amount_khr is recomputed as applied_minor x fx / 10000 (rounded).
// Payments are financial history: no soft-delete/restore (no deleted_at
// column) - 0010 makes posted amounts immutable on top of that.
// =========================================================================

// Pull the order's money context (currency, fx, shift, cashier). false
// when the order id is unknown - the caller fails the whole write.
static bool payment_order_context(db_t *db, String_View order_id,
                                  char *currency, size_t currency_sz,
                                  long long *fx_x100,
                                  char *shift_id, size_t shift_sz,
                                  char *staff_id, size_t staff_sz)
{
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db,
            "SELECT o.currency_code, o.fx_rate_x100, "
            "COALESCE(o.shift_id, ''), o.staff_id "
            "FROM orders o WHERE o.id = ?;", &stmt)) {
        return_defer(false);
    }
    if (!sql_bind(&stmt, 1, SQL_SV(order_id))) return_defer(false);
    if (sql_step(&stmt) != SQL_ROW)            return_defer(false);
    snprintf(currency, currency_sz, "%s",
             sql_col_text(&stmt, 0) ? sql_col_text(&stmt, 0) : "KHR");
    const char *fx = sql_col_text(&stmt, 1);
    *fx_x100 = fx ? atoll(fx) : 100;
    snprintf(shift_id, shift_sz, "%s",
             sql_col_text(&stmt, 2) ? sql_col_text(&stmt, 2) : "");
    snprintf(staff_id, staff_sz, "%s",
             sql_col_text(&stmt, 3) ? sql_col_text(&stmt, 3) : "");
defer:
    sql_finalize(&stmt);
    return result;
}

static bool create_payment(db_t *db, const char *id,
                           String_View *values, size_t count)
{
    if (count < pay_fields.count) return false;
    // fields: applied_minor, payment_status, transaction_ref (required),
    //         payment_method_dict_id, raw_payload, order_id (optional).
    String_View order_id = values[5];
    if (order_id.count == 0) return false;

    char currency[8] = {0}, shift_id[40] = {0}, staff_id[40] = {0};
    long long fx_x100 = 100;
    if (!payment_order_context(db, order_id, currency, sizeof(currency),
                               &fx_x100, shift_id, sizeof(shift_id),
                               staff_id, sizeof(staff_id))) {
        return false;
    }
long long applied = 0;
    if (values[0].count != 0) {
        applied = atoll(temp_sprintf("%.*s", (int)values[0].count, values[0].data));
    }
    if (applied < 0) applied = 0;
    bool usd = currency[0] == 'U';
    long long base_khr = applied;
    if (usd) {
        base_khr = (applied * fx_x100 + 5000) / 10000;
    }

    static const char q[] =
        "INSERT INTO payments "
        "(id, order_id, shift_id, received_by_staff_id, "
        "payment_method_dict_id, payment_type, "
        "currency_code, fx_rate_x100, tendered_minor, "
        "change_minor, change_currency, applied_minor, "
        "base_amount_khr, payment_status, transaction_ref, "
        "raw_payload) "
        "VALUES (?, ?, ?, ?, ?, 'PAYMENT', ?, ?, ?, 0, ?, ?, ?, ?, ?, ?);";
    sql_val shift_bind = SQL_NIL();
    if (shift_id[0] != '\0') {
        shift_bind = SQL_SV(sv_from_cstr(shift_id));
    }
    String_View status = sv_from_cstr("COMPLETED");
    if (values[1].count != 0) {
        status = values[1];
    }
    return sql_exec(db, q,
        SQL_SV(sv_from_cstr(id)),
        SQL_SV(order_id),
        shift_bind,
        SQL_SV(sv_from_cstr(staff_id)),
        sql_field_val(&pay_fields.items[3], values[3]),
        SQL_SV(sv_from_cstr(currency)),
        SQL_I(fx_x100),
        SQL_I(applied),
        SQL_SV(sv_from_cstr(currency)),
        SQL_I(applied),
        SQL_I(base_khr),
        SQL_SV(status),
        sql_field_val(&pay_fields.items[2], values[2]),
        sql_field_val(&pay_fields.items[4], values[4]));
}

// raw_payload is not a form column -> not UPDATEd. A changed applied_minor
// recomputes base_amount_khr in a second statement (fx rides the row).
static bool update_payment(db_t *db, String_View *values, size_t count,
                           String_View id)
{
    if (count < pay_fields.count) return false;
    // trg_payments_immutable_amount (Phase 5 -> C): applied_minor is money
    // history - changing it would silently rewrite what the drawer took.
    // order_id/payment_type/currency_code are not form columns and never
    // reach this UPDATE. Post a REFUND payment instead.
    if (values[0].count != 0) {
        long long want = atoll(temp_sprintf("%.*s", (int) values[0].count,
                                            values[0].data));
        static const char *const rd[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT applied_minor FROM payments WHERE id = ?;",
            [SQL_MYSQL]    = "SELECT applied_minor FROM payments WHERE id = ?;",
            [SQL_POSTGRES] = "SELECT applied_minor FROM payments WHERE id = $1;",
        };
        sql_stmt rst = {0};
        bool got = false;
        long long have = 0;
        if (sql_prepare_bind(db, rd[db->lang], &rst, SQL_SV(id))) {
            if (sql_step(&rst) == SQL_ROW) {
                have = sql_column_int64(&rst, 0);
                got = true;
            }
            sql_finalize(&rst);
        }
        if (got && want != have) {
            nob_log(NOB_ERROR,
                    "payments: applied_minor is immutable (%lld -> %lld); "
                    "post a REFUND payment instead", have, want);
            return false;
        }
    }
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE payments SET "
                         "payment_method_dict_id = COALESCE(NULLIF(?, ''), "
                         "payment_method_dict_id), "
                         "applied_minor = COALESCE(?, applied_minor), "
                         "payment_status = COALESCE(NULLIF(?, ''), payment_status), "
                         "transaction_ref = COALESCE(NULLIF(?, ''), transaction_ref) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE payments SET "
                         "payment_method_dict_id = COALESCE(NULLIF(?, ''), "
                         "payment_method_dict_id), "
                         "applied_minor = COALESCE(?, applied_minor), "
                         "payment_status = COALESCE(NULLIF(?, ''), payment_status), "
                         "transaction_ref = COALESCE(NULLIF(?, ''), transaction_ref) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE payments SET "
                         "payment_method_dict_id = COALESCE(NULLIF($1, ''), "
                         "payment_method_dict_id), "
                         "applied_minor = COALESCE($2, applied_minor), "
                         "payment_status = COALESCE(NULLIF($3, ''), payment_status), "
                         "transaction_ref = COALESCE(NULLIF($4, ''), transaction_ref) "
                         "WHERE id = $5;",
    };
    if (!sql_exec(db, q[db->lang],
            sql_null_if_empty(values[3]),
            sql_null_or_int(values[0]),
            SQL_SV(values[1]),
            sql_null_if_empty(values[2]),
            SQL_SV(id))) {
        return false;
    }

    if (values[0].count != 0) {
        static const char *const bq[SQL_LANG_COUNT] = {
            [SQL_SQLITE] = "UPDATE payments SET base_amount_khr = "
                           "CASE WHEN currency_code = 'USD' "
                           "THEN (applied_minor * fx_rate_x100 + 5000) / 10000 "
                           "ELSE applied_minor END "
                           "WHERE id = ?;",
            [SQL_MYSQL]  = "UPDATE payments SET base_amount_khr = "
                           "CASE WHEN currency_code = 'USD' "
                           "THEN (applied_minor * fx_rate_x100 + 5000) DIV 10000 "
                           "ELSE applied_minor END "
                           "WHERE id = ?;",
            [SQL_POSTGRES] = "UPDATE payments SET base_amount_khr = "
                           "CASE WHEN currency_code = 'USD' "
                           "THEN (applied_minor * fx_rate_x100 + 5000) / 10000 "
                           "ELSE applied_minor END "
                           "WHERE id = $1;",
        };
        return sql_exec(db, bq[db->lang], SQL_SV(id));
    }
    return true;
}

// Financial history: payments carry no deleted_at (Phase 1) - deleting a
// payment would silently erase money. update_payment() freezes the applied
// amount (the old trg_payments_immutable_amount, now enforced in C).

SERVE_CREATE(pos_payments, payment, pay_fields)
SERVE_UPDATE(pos_payments, payment, pay_fields)
