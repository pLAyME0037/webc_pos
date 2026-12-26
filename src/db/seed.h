// Phase 4 three-layer split (wiki/webc_refactor-embedded_multi-db_schema-
// c_business_layer-tmp_plan.md):
//
//   Layer 1  migrations/0000_demo.sql + migrations/0001_schema.sql
//            (schema only - tables, indexes, views; applied by schema.c)
//   Layer 2  seed_baseline_run() - system reference rows from
//            seeds/baseline.<dialect>.sql (currencies, dictionaries,
//            chart_of_accounts, languages, translations, tax/nssf/payroll
//            rules, approval rules, permissions, interaction kinds,
//            system configs).
//   Layer 3  seed_demo_run() - demo tenant rows from seeds/demo.<dialect>.sql
//            plus resource/geo_admin.tsv into provinces/districts/communes/
//            villages, gated on WEBC_DEMO (test/run.sh exports it; the
//            `webc seed` subcommand sets it too).
//
// Layers 2 and 3 run inside the bootstrap transaction in src/db/db.c, so
// each layer is atomic and gated on an empty marker table: re-opening a
// database never re-seeds, and no data ever travels as a migration row.
#ifndef SRC_DB_SEED_H_
#define SRC_DB_SEED_H_

#include "sql.h"

bool seed_baseline_run(db_t *db);
bool seed_demo_run(db_t *db);
bool seed_geo_run(db_t *db);
bool webc_demo_enabled(void);

// SELECT COUNT(*) gate: *empty = the marker table has no rows yet, i.e.
// the layer still has to run inside the current bootstrap transaction.
static inline bool seed_gate_empty(db_t *db, const char *count_sql,
                                   bool *empty)
{
    sql_stmt st = {0};
    if (!sql_prepare(db, count_sql, &st)) return false;
    Sql_Step rc = sql_step(&st);
    long long rows = rc == SQL_ROW ? sql_col_int64(&st, 0) : -1;
    sql_finalize(&st);
    if (rc != SQL_ROW) return false;
    *empty = rows == 0;
    return true;
}

#endif // SRC_DB_SEED_H_
