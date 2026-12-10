#include "payments.h"

#include "src/layout/master_child.h"
#include "src/core/webc_template.h"
#include "src/db/db.h"
#include "src/pos/pos_util.h"
#include "src/http/utils.h"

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

static bool create_payment(db_t *db, String_View *fields, size_t count) {
    if (count < 6) return false;
    // fields: applied_minor, payment_status, transaction_ref (required),
    //         payment_method_dict_id, raw_payload, order_id (optional).
    String_View order_id = fields[5];
    if (order_id.count == 0) return false;

    char currency[8] = {0}, shift_id[40] = {0}, staff_id[40] = {0};
    long long fx_x100 = 100;
    if (!payment_order_context(db, order_id, currency, sizeof(currency),
                               &fx_x100, shift_id, sizeof(shift_id),
                               staff_id, sizeof(staff_id))) {
        return false;
    }
    long long applied = fields[0].count ? atoll(temp_sprintf(
        "%.*s", (int) fields[0].count, fields[0].data)) : 0;
    if (applied < 0) applied = 0;
    // KHR minor units are riels (already base); USD cents x fx / 10000.
    bool usd = currency[0] == 'U';
    long long base_khr = usd ? (applied * fx_x100 + 5000) / 10000 : applied;

    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "INSERT INTO payments "
                         "(order_id, shift_id, received_by_staff_id, "
                          "payment_method_dict_id, payment_type, "
                          "currency_code, fx_rate_x100, tendered_minor, "
                          "change_minor, change_currency, applied_minor, "
                          "base_amount_khr, payment_status, transaction_ref, "
                          "raw_payload) "
                         "VALUES (?, ?, ?, ?, 'PAYMENT', ?, ?, ?, 0, ?, ?, "
                                 "?, ?, ?, ?);",
        [SQL_MYSQL]    = "INSERT INTO payments "
                         "(order_id, shift_id, received_by_staff_id, "
                          "payment_method_dict_id, payment_type, "
                          "currency_code, fx_rate_x100, tendered_minor, "
                          "change_minor, change_currency, applied_minor, "
                          "base_amount_khr, payment_status, transaction_ref, "
                          "raw_payload) "
                         "VALUES (?, ?, ?, ?, 'PAYMENT', ?, ?, ?, 0, ?, ?, "
                                 "?, ?, ?, ?);",
        [SQL_POSTGRES] = "INSERT INTO payments "
                         "(order_id, shift_id, received_by_staff_id, "
                          "payment_method_dict_id, payment_type, "
                          "currency_code, fx_rate_x100, tendered_minor, "
                          "change_minor, change_currency, applied_minor, "
                          "base_amount_khr, payment_status, transaction_ref, "
                          "raw_payload) "
                         "VALUES ($1, $2, $3, $4, 'PAYMENT', $5, $6, $7, 0, "
                                 "$8, $9, $10, $11, $12, $13);",
    };
    const char *fxs = temp_sprintf("%lld", fx_x100);
    const char *app = temp_sprintf("%lld", applied);
    const char *bkh = temp_sprintf("%lld", base_khr);
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))           return_defer(false);
    if (!sql_bind(&stmt, 1, SQL_SV(order_id)))          return_defer(false);
    if (!sql_bind(&stmt, 2, shift_id[0]
        ? SQL_SV(sv_from_cstr(shift_id)) : SQL_NIL()))  return_defer(false);
    if (!sql_bind(&stmt, 3, SQL_SV(sv_from_cstr(staff_id))))
                                                         return_defer(false);
    if (!sql_bind(&stmt, 4, sql_fgsv(fields[3])))       return_defer(false);
    if (!sql_bind(&stmt, 5, SQL_SV(sv_from_cstr(currency))))
                                                         return_defer(false);
    if (!sql_bind(&stmt, 6, SQL_SV(sv_from_cstr(fxs)))) return_defer(false);
    if (!sql_bind(&stmt, 7, SQL_SV(sv_from_cstr(app)))) return_defer(false);
    if (!sql_bind(&stmt, 8, SQL_SV(sv_from_cstr(currency))))
                                                         return_defer(false);
    if (!sql_bind(&stmt, 9, SQL_SV(sv_from_cstr(app)))) return_defer(false);
    if (!sql_bind(&stmt, 10, SQL_SV(sv_from_cstr(bkh)))) return_defer(false);
    String_View status = fields[1].count ? fields[1] : sv_from_cstr("COMPLETED");
    if (!sql_bind(&stmt, 11, SQL_SV(status)))            return_defer(false);
    if (!sql_bind(&stmt, 12, sql_fgsv(fields[2])))       return_defer(false);
    if (!sql_bind(&stmt, 13, sql_fgsv(fields[4])))       return_defer(false);
    if (!sql_final_step(&stmt))                         return_defer(false);
defer:
    sql_finalize(&stmt);
    return result;
}

// raw_payload is not a form column -> not UPDATEd. A changed applied_minor
// recomputes base_amount_khr in a second statement (fx rides the row).
static bool update_payment(db_t *db, String_View *fields, size_t count,
                           String_View id)
{
    if (count < 6) return false;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "UPDATE payments SET "
                         "payment_method_dict_id = COALESCE(NULLIF(?, ''), "
                         "payment_method_dict_id), "
                         "applied_minor = COALESCE(NULLIF(?, ''), "
                         "applied_minor), "
                         "payment_status = COALESCE(NULLIF(?, ''), payment_status), "
                         "transaction_ref = COALESCE(NULLIF(?, ''), transaction_ref) "
                         "WHERE id = ?;",
        [SQL_MYSQL]    = "UPDATE payments SET "
                         "payment_method_dict_id = COALESCE(NULLIF(?, ''), "
                         "payment_method_dict_id), "
                         "applied_minor = COALESCE(NULLIF(?, ''), "
                         "applied_minor), "
                         "payment_status = COALESCE(NULLIF(?, ''), payment_status), "
                         "transaction_ref = COALESCE(NULLIF(?, ''), transaction_ref) "
                         "WHERE id = ?;",
        [SQL_POSTGRES] = "UPDATE payments SET "
                         "payment_method_dict_id = COALESCE(NULLIF($1, ''), "
                         "payment_method_dict_id), "
                         "applied_minor = COALESCE(NULLIF($2, ''), "
                         "applied_minor), "
                         "payment_status = COALESCE(NULLIF($3, ''), payment_status), "
                         "transaction_ref = COALESCE(NULLIF($4, ''), transaction_ref) "
                         "WHERE id = $5;",
    };
    sql_stmt stmt = {0};
    bool result = true;
    if (!sql_prepare(db, q[db->lang], &stmt))     return_defer(false);
    if (!sql_bind(&stmt, 1, sql_fgsv(fields[3]))) return_defer(false);  // method
    if (!sql_bind(&stmt, 2, SQL_SV(fields[0])))   return_defer(false);  // applied
    if (!sql_bind(&stmt, 3, SQL_SV(fields[1])))   return_defer(false);  // status
    if (!sql_bind(&stmt, 4, sql_fgsv(fields[2]))) return_defer(false);  // ref
    if (!sql_bind(&stmt, 5, SQL_SV(id)))          return_defer(false);
    if (!sql_final_step(&stmt))                   return_defer(false);

    if (fields[0].count) {
        sql_finalize(&stmt);
        stmt = (sql_stmt) {0};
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
        if (!sql_prepare(db, bq[db->lang], &stmt)) return_defer(false);
        if (!sql_bind(&stmt, 1, SQL_SV(id)))       return_defer(false);
        if (!sql_final_step(&stmt))                return_defer(false);
    }
defer:
    sql_finalize(&stmt);
    return result;
}

// Financial history: payments carry no deleted_at (Phase 1) - deleting a
// payment would silently erase money. 0010 additionally freezes posted
// amounts behind trg_payments_immutable_amount.

static const char *pay_fields[] = { "applied_minor", "payment_status",
                                    "transaction_ref" };
static const char *pay_opt_fields[] = {
    "payment_method_dict_id", "raw_payload", "order_id",
};
SERVE_CREATE(pos_payments, payment, pay_fields, pay_opt_fields)
SERVE_UPDATE(pos_payments, payment, pay_fields, pay_opt_fields)
