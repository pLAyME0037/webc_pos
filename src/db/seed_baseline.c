// Phase 4 Layer 2: system baseline seeds (see src/db/seed.h).
//
// The SQL lives in seeds/baseline.<dialect>.sql - a verbatim port of the
// data statements from the old migrations/0003, 0006, 0011, 0013, 0014,
// 0016 and 0018 (trigger bodies, users_pos and *_new rebuild copies
// excluded) - bundled like migrations and executed with sql_exec_script
// inside the bootstrap transaction.
//
// The layer is gated on an empty `currencies` table: the transaction is
// atomic, so "currencies has rows" means "the whole layer committed" and
// re-opening never re-seeds. Per-dialect files keep the old dialect
// syntax (INSERT OR IGNORE / INSERT IGNORE / ON CONFLICT DO NOTHING,
// strftime vs DATE_SUB, ...) exactly as it was.

#include <string.h>

#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "sql.h"
#include "seed.h"
#include "src/http/serve.h"

static const char *baseline_seed_path(const db_t *db) {
    switch (db->lang) {
    case SQL_MYSQL:    return "./seeds/baseline.mysql.sql";
    case SQL_POSTGRES: return "./seeds/baseline.postgres.sql";
    default:           return "./seeds/baseline.sqlite3.sql";
    }
}

bool seed_baseline_run(db_t *db) {
    if (!db) return false;

    bool empty = false;
    if (!seed_gate_empty(db, "SELECT COUNT(*) FROM currencies;", &empty)) {
        return false;
    }
    if (!empty) return true;

    const unsigned char *data = NULL;
    size_t size = 0;
    const char *path = baseline_seed_path(db);
    if (!bundle_find_data(path, &data, &size)) {
        nob_log(NOB_ERROR, "seed_baseline: %s is not in the bundle", path);
        return false;
    }
    if (!sql_exec_script(db, (const char *) data)) {
        nob_log(NOB_ERROR, "seed_baseline: %s: %s", path, db_errmsg(db));
        return false;
    }
    nob_log(NOB_INFO, "seed: baseline rows in place");
    return true;
}
