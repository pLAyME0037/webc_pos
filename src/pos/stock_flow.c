#include "stock_flow.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "src/platform/platform.h"

#include "third_party/nob/nob.h"
#include "src/auth/auth.h"
#include "src/core/audit.h"
#include "src/http/utils.h"
#include "src/pos/fifo.h"
#include "src/pos/journal.h"

// Phase 1 fixed POS rate until exchange_rates feeds back: 400,000 x100
// KHR per USD (same figure sale.c and checkout.c use).
#define STOCK_FLOW_FX_USD_X100 400000LL

// Minor units of `usd` currency -> base KHR riels.
static long long sf_minor_to_khr(long long minor, bool usd) {
    return usd ? (minor * STOCK_FLOW_FX_USD_X100 + 5000) / 10000 : minor;
}

static void sf_err(char *err, size_t err_sz, const char *msg) {
    if (err && err_sz) snprintf(err, err_sz, "%s", msg);
}

// stock_ledger.created_by is NOT NULL: form value -> signed-in user ->
// first seeded user (the same deterministic fallback ledger.c uses).
static const char *sf_actor(db_t *db, const char *created_by) {
    if (created_by && created_by[0]) return created_by;
    const Auth_User *au = auth_current_user();
    if (au && au->id && au->id[0]) return au->id;
    static const char *const q[SQL_LANG_COUNT] = {
        [SQL_SQLITE]   = "SELECT id FROM users ORDER BY id LIMIT 1;",
        [SQL_MYSQL]    = "SELECT id FROM users ORDER BY id LIMIT 1;",
        [SQL_POSTGRES] = "SELECT id FROM users ORDER BY id LIMIT 1;",
    };
    sql_stmt st = {0};
    const char *out = NULL;
    if (sql_prepare(db, q[db->lang], &st) && sql_step(&st) == SQL_ROW) {
        const char *id = sql_col_text(&st, 0);
        if (id) out = temp_sprintf("%s", id);
    }
    sql_finalize(&st);
    return out;
}

// stock_cost_lots.source_type CHECK: GRN | OPENING | RETURN | ADJUST_IN |
// TRANSFER_IN - map the ledger's looser reference_type onto it.
static const char *sf_lot_source(const char *ref_type) {
    if (!strcmp(ref_type, "OPENING"))  return "OPENING";
    if (!strcmp(ref_type, "GRN"))      return "GRN";
    if (!strcmp(ref_type, "RETURN"))   return "RETURN";
    if (!strcmp(ref_type, "TRANSFER")) return "TRANSFER_IN";
    return "ADJUST_IN";
}

static bool stock_move_impl(const char *forced_ledger_id,
                            db_t       *db,
                            const char *stock_id,
                            long long   delta_milli,
                            const char *ref_type,
                            const char *ref_id,
                            long long   unit_cost_khr,
                            const char *created_by,
                            const char *note,
                            bool        skip_journal,
                            Stock_Move_Result *out,
                            char *err, size_t err_sz)
{
    if (out) memset(out, 0, sizeof *out);
    if (!db || !stock_id || !stock_id[0] || !ref_type || !ref_type[0]) {
        sf_err(err, err_sz, "stock move: missing stock or reason");
        return false;
    }
    if (unit_cost_khr < 0) {
        sf_err(err, err_sz, "stock move: negative unit cost");
        return false;
    }
    if (delta_milli == 0) return true; // nothing to move (no ledger row:
                                       // stock_ledger.qty_change != 0)

    // ---- 1. live row: quantity, location, product, threshold ----------
    long long old_qty = 0, min_milli = 0;
    char org[40] = {0}, prod[40] = {0};
    {
        static const char *const rd[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "SELECT quantity_milli, org_unit_id, product_id, "
                             "min_threshold_milli FROM inventory_stocks "
                             "WHERE id = ?;",
            [SQL_MYSQL]    = "SELECT quantity_milli, org_unit_id, product_id, "
                             "min_threshold_milli FROM inventory_stocks "
                             "WHERE id = ?;",
            [SQL_POSTGRES] = "SELECT quantity_milli, org_unit_id, product_id, "
                             "min_threshold_milli FROM inventory_stocks "
                             "WHERE id = $1;",
        };
        sql_stmt st = {0};
        bool got = false;
        if (sql_prepare(db, rd[db->lang], &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(stock_id)))
            && sql_step(&st) == SQL_ROW) {
            const char *q  = sql_col_text(&st, 0);
            const char *o  = sql_col_text(&st, 1);
            const char *p  = sql_col_text(&st, 2);
            const char *mn = sql_col_text(&st, 3);
            old_qty  = q ? atoll(q) : 0;
            min_milli = mn ? atoll(mn) : 0;
            snprintf(org, sizeof org, "%s", o ? o : "");
            snprintf(prod, sizeof prod, "%s", p ? p : "");
            got = org[0] != '\0' && prod[0] != '\0';
        }
        sql_finalize(&st);
        if (!got) {
            sf_err(err, err_sz, "stock move: stock row not found");
            return false;
        }
    }

    // ---- 2. never below zero ------------------------------------------
    long long new_qty = old_qty + delta_milli;
    if (new_qty < 0) {
        sf_err(err, err_sz,
               "stock move: would take the quantity below zero");
        return false;
    }

    // ---- 3. cost of the movement (lots first, legacy fallback) --------
    long long cost_khr = 0, unit_out_khr = 0;
    Fifo_Segment segs[FIFO_MAX_SEGMENTS];
    size_t nseg = 0;
    if (delta_milli < 0) {
        long long need = -delta_milli;
        if (fifo_available_milli(db, org, prod) >= need) {
            char ferr[160] = {0};
            long long take = fifo_take(db, org, prod, need, segs, &nseg,
                                       ferr, sizeof ferr);
            if (take < 0) {
                sf_err(err, err_sz, "stock move: could not consume FIFO lots");
                return false;
            }
            cost_khr = -take;
            unit_out_khr = need > 0 ? (take * 1000) / need : 0;
        } else {
            // Lots do not cover the line: legacy figure, lots untouched
            // (identical rule to a sale line - wiki/finance.md 4.1).
            static const char *const pq[SQL_LANG_COUNT] = {
                [SQL_SQLITE]   = "SELECT cost_price_minor, base_currency "
                                 "FROM products WHERE id = ?;",
                [SQL_MYSQL]    = "SELECT cost_price_minor, base_currency "
                                 "FROM products WHERE id = ?;",
                [SQL_POSTGRES] = "SELECT cost_price_minor, base_currency "
                                 "FROM products WHERE id = $1;",
            };
            sql_stmt st = {0};
            long long minor = 0;
            bool usd = false;
            if (sql_prepare(db, pq[db->lang], &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(prod)))
                && sql_step(&st) == SQL_ROW) {
                const char *c = sql_col_text(&st, 0);
                const char *u = sql_col_text(&st, 1);
                minor = c ? atoll(c) : 0;
                usd = u && u[0] == 'U';
            }
            sql_finalize(&st);
            unit_out_khr = sf_minor_to_khr(minor, usd);
            cost_khr = -((unit_out_khr * need + 500) / 1000);
        }
    } else if (unit_cost_khr > 0) {
        unit_out_khr = unit_cost_khr;
        cost_khr = (unit_cost_khr * delta_milli + 500) / 1000;
    }

    // ---- 4. quantity ---------------------------------------------------
    {
        static const char *const up[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "UPDATE inventory_stocks SET quantity_milli = ? "
                             "WHERE id = ?;",
            [SQL_MYSQL]    = "UPDATE inventory_stocks SET quantity_milli = ? "
                             "WHERE id = ?;",
            [SQL_POSTGRES] = "UPDATE inventory_stocks SET quantity_milli = $1 "
                             "WHERE id = $2;",
        };
        sql_stmt st = {0};
        bool ok = sql_prepare(db, up[db->lang], &st)
            && sql_bind(&st, 1, SQL_I(new_qty))
            && sql_bind(&st, 2, SQL_SV(sv_from_cstr(stock_id)))
            && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            sf_err(err, err_sz, "stock move: could not update quantity");
            return false;
        }
    }

    // ---- 5. append-only ledger row (balance computed, never trusted) --
    const char *who = sf_actor(db, created_by);
    if (!who) {
        sf_err(err, err_sz, "stock move: no user to record the movement");
        return false;
    }
    char ledger_id[37] = {0};
    if (forced_ledger_id && forced_ledger_id[0]) {
        snprintf(ledger_id, sizeof ledger_id, "%.36s", forced_ledger_id);
    } else if (!webc_uuid(ledger_id)) {
        sf_err(err, err_sz, "stock move: could not allocate ledger id");
        return false;
    }
    {
        static const char lq[] = "INSERT INTO stock_ledger (id, stock_id, "
                                 "reference_type, reference_id, qty_change_milli, "
                                 "balance_after_milli, unit_cost_khr, "
                                 "total_cost_khr, created_by, note) "
                                 "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
        sql_stmt st      = {0};
        sql_val ref_val  = SQL_NIL();
        sql_val note_val = SQL_NIL();
        long long uc     = unit_out_khr;
        if (ref_id && ref_id[0]) ref_val  = SQL_SV(sv_from_cstr(ref_id));
        if (note && note[0])     note_val = SQL_SV(sv_from_cstr(note));
        if (uc < 0) uc = 0;
        bool ok = sql_prepare(db, lq, &st)
                  && sql_bind(&st, 1, SQL_SV(sv_from_cstr(ledger_id)))
                  && sql_bind(&st, 2, SQL_SV(sv_from_cstr(stock_id)))
                  && sql_bind(&st, 3, SQL_SV(sv_from_cstr(ref_type)))
                  && sql_bind(&st, 4, ref_val)
                  && sql_bind(&st, 5, SQL_I(delta_milli))
                  && sql_bind(&st, 6, SQL_I(new_qty))
                  && sql_bind(&st, 7, SQL_I(uc))
                  && sql_bind(&st, 8, SQL_I(cost_khr))
                  && sql_bind(&st, 9, SQL_SV(sv_from_cstr(who)))
                  && sql_bind(&st, 10, note_val)
                  && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            sf_err(err, err_sz, "stock move: could not write the ledger row");
            return false;
        }
    }

    // ---- 6a. outbound: link the consumed lots to this ledger row ------
    if (delta_milli < 0 && nseg > 0) {
        static const char *const aq[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "INSERT INTO stock_lot_allocations "
                             "(stock_ledger_id, lot_id, qty_milli, "
                              "unit_cost_khr, total_cost_khr) "
                             "VALUES (?, ?, ?, ?, ?);",
            [SQL_MYSQL]    = "INSERT INTO stock_lot_allocations "
                             "(stock_ledger_id, lot_id, qty_milli, "
                              "unit_cost_khr, total_cost_khr) "
                             "VALUES (?, ?, ?, ?, ?);",
            [SQL_POSTGRES] = "INSERT INTO stock_lot_allocations "
                             "(stock_ledger_id, lot_id, qty_milli, "
                              "unit_cost_khr, total_cost_khr) "
                             "VALUES ($1, $2, $3, $4, $5);",
        };
        for (size_t s = 0; s < nseg; ++s) {
            sql_stmt st = {0};
            bool ok = sql_prepare(db, aq[db->lang], &st)
                && sql_bind(&st, 1, SQL_SV(sv_from_cstr(ledger_id)))
                && sql_bind(&st, 2, SQL_SV(sv_from_cstr(segs[s].lot_id)))
                && sql_bind(&st, 3, SQL_I(segs[s].qty_milli))
                && sql_bind(&st, 4, SQL_I(segs[s].unit_cost_khr))
                && sql_bind(&st, 5, SQL_I(segs[s].total_cost_khr))
                && sql_final_step(&st);
            sql_finalize(&st);
            if (!ok) {
                sf_err(err, err_sz,
                       "stock move: could not record the lot allocation");
                return false;
            }
        }
    }

    // ---- 6b. inbound with a known cost: create the FIFO lot ----------
    if (delta_milli > 0 && unit_cost_khr > 0) {
        static const char *const gq[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "INSERT INTO stock_cost_lots (org_unit_id, "
                             "product_id, source_type, source_item_id, "
                             "qty_received_milli, qty_remaining_milli, "
                             "unit_cost_khr) VALUES (?, ?, ?, ?, ?, ?, ?);",
            [SQL_MYSQL]    = "INSERT INTO stock_cost_lots (org_unit_id, "
                             "product_id, source_type, source_item_id, "
                             "qty_received_milli, qty_remaining_milli, "
                             "unit_cost_khr) VALUES (?, ?, ?, ?, ?, ?, ?);",
            [SQL_POSTGRES] = "INSERT INTO stock_cost_lots (org_unit_id, "
                             "product_id, source_type, source_item_id, "
                             "qty_received_milli, qty_remaining_milli, "
                             "unit_cost_khr) VALUES ($1, $2, $3, $4, $5, $6, "
                             "$7);",
        };
        sql_stmt st = {0};
        bool ok = sql_prepare(db, gq[db->lang], &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(org)))
            && sql_bind(&st, 2, SQL_SV(sv_from_cstr(prod)))
            && sql_bind(&st, 3, SQL_SV(sv_from_cstr(sf_lot_source(ref_type))))
            && sql_bind(&st, 4, ref_id && ref_id[0]
                        ? SQL_SV(sv_from_cstr(ref_id)) : SQL_NIL())
            && sql_bind(&st, 5, SQL_I(delta_milli))
            && sql_bind(&st, 6, SQL_I(delta_milli))
            && sql_bind(&st, 7, SQL_I(unit_cost_khr))
            && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            sf_err(err, err_sz, "stock move: could not create the cost lot");
            return false;
        }
    }

    // ---- 7. crossing the min threshold: one LOW_STOCK alert -----------
    int raised = 0;
    if (min_milli > 0 && old_qty > min_milli && new_qty <= min_milli) {
        static const char *const sq[SQL_LANG_COUNT] = {
            [SQL_SQLITE]   = "INSERT INTO system_alerts (user_id, order_id, "
                             "alert_type, raw_payload) VALUES "
                             "(NULL, NULL, 'LOW_STOCK', ?);",
            [SQL_MYSQL]    = "INSERT INTO system_alerts (user_id, order_id, "
                             "alert_type, raw_payload) VALUES "
                             "(NULL, NULL, 'LOW_STOCK', ?);",
            [SQL_POSTGRES] = "INSERT INTO system_alerts (user_id, order_id, "
                             "alert_type, raw_payload) VALUES "
                             "(NULL, NULL, 'LOW_STOCK', $1);",
        };
        const char *payload = temp_sprintf(
            "{\"stock_id\":\"%s\",\"product_id\":\"%s\","
            "\"quantity_milli\":%lld,\"min_threshold_milli\":%lld}",
            stock_id, prod, new_qty, min_milli);
        sql_stmt st = {0};
        bool ok = sql_prepare(db, sq[db->lang], &st)
            && sql_bind(&st, 1, SQL_SV(sv_from_cstr(payload)))
            && sql_final_step(&st);
        sql_finalize(&st);
        if (!ok) {
            sf_err(err, err_sz, "stock move: could not raise the alert");
            return false;
        }
        raised = 1;
    }

    // ---- 8. journal when money moved (caller's txn, mirror rules) -----
    // skip_journal: the GRN handler posts one consolidated entry for the
    // whole receipt instead of one per line (stock_move_ex contract).
    if (!skip_journal && cost_khr != 0) {
        long long amt = cost_khr < 0 ? -cost_khr : cost_khr;
        Journal_Line jl[2];
        const char *src;
        if (cost_khr < 0) {
            jl[0] = (Journal_Line){ "COA_6510", 1, "KHR", amt, 100, amt };
            jl[1] = (Journal_Line){ "COA_1200", 0, "KHR", amt, 100, amt };
            src = !strcmp(ref_type, "SHRINKAGE") ? "STOCK_SHRINKAGE"
                                                 : "INVENTORY_ADJUST";
        } else {
            jl[0] = (Journal_Line){ "COA_1200", 1, "KHR", amt, 100, amt };
            jl[1] = (Journal_Line){ "COA_2020", 0, "KHR", amt, 100, amt };
            src = "INVENTORY_ADJUST";
        }
        char today[12] = {0};
        {
            time_t now = time(NULL);
            struct tm tmv;
            localtime_r(&now, &tmv);
            strftime(today, sizeof today, "%Y-%m-%d", &tmv);
        }
        const char *desc = note && note[0] ? note
                           : temp_sprintf("Stock %s %s", ref_type, stock_id);
        char jerr[192] = {0};
        Journal_Result jr = journal_post(db, org, today, src, ledger_id,
                                         desc, who, jl, 2, jerr,
                                         sizeof jerr);
        if (jr == JOURNAL_VIOLATION) {
            if (err && err_sz) snprintf(err, err_sz, "stock move journal: %s", jerr);
            return false;
        }
        if (jr == JOURNAL_NO_PERIOD) {
            nob_log(NOB_WARNING,
                    "stock move %s: no fiscal period covers %s, journal "
                    "skipped", ledger_id, today);
        }
    }

    if (out) {
        snprintf(out->ledger_id, sizeof out->ledger_id, "%s", ledger_id);
        out->balance_after = new_qty;
        out->cost_khr = cost_khr;
        out->low_stock_alert = raised;
    }
    return true;
}

bool stock_move_with_id(db_t *db, const char *ledger_id,
                        const char *stock_id, long long delta_milli,
                        const char *ref_type, const char *ref_id,
                        long long unit_cost_khr, const char *created_by,
                        const char *note, Stock_Move_Result *out,
                        char *err, size_t err_sz)
{
    return stock_move_impl(ledger_id, db, stock_id, delta_milli, ref_type,
                           ref_id, unit_cost_khr, created_by, note,
                           /*skip_journal=*/false, out, err, err_sz);
}

bool stock_move(db_t *db, const char *stock_id, long long delta_milli,
                const char *ref_type, const char *ref_id,
                long long unit_cost_khr, const char *created_by,
                const char *note, Stock_Move_Result *out,
                char *err, size_t err_sz)
{
    return stock_move_impl(NULL, db, stock_id, delta_milli, ref_type,
                           ref_id, unit_cost_khr, created_by, note,
                           /*skip_journal=*/false, out, err, err_sz);
}

bool stock_move_ex(db_t *db, const char *stock_id, long long delta_milli,
                   const char *ref_type, const char *ref_id,
                   long long unit_cost_khr, const char *created_by,
                   const char *note, bool skip_journal,
                   Stock_Move_Result *out,
                   char *err, size_t err_sz)
{
    return stock_move_impl(NULL, db, stock_id, delta_milli, ref_type,
                           ref_id, unit_cost_khr, created_by, note,
                           skip_journal, out, err, err_sz);
}
