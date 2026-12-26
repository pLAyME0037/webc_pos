#ifndef SRC_DB_H_
#define SRC_DB_H_

#include <stdbool.h>
#include "sql.h"

#define DB_POOL_SIZE    8
#define DB_INVALID_ID (-1)

typedef int Db_Id;

/* Registered primary and geo store IDs (populated at startup in main()). */
extern Db_Id DB_PRIMARY;
extern Db_Id DB_GEO;
extern bool  WEBC_TRACE_MIGRATION_QUERIES;

typedef enum {
    DB_MISMATCH_ABORT = 0,      // fail closed on migration sha256 mismatch
    DB_MISMATCH_REBUILD_BACKUP, // backup + rebuild; abort if restore fails
} Db_Mismatch_Policy;

typedef struct {
    const char        *name;           // logical store name ("primary", "geo", ...)
    const char        *dsn;            // full DSN with optional dialect prefix
    const char        *default_sql;    // fallback dialect when dsn has no prefix
    const char        *mig_prefix;     // "" for root migrations, "geo/" for geo
    bool               pooled;         // true -> dedicated lazy pool of DB_POOL_SIZE
    bool               prepare_layout; // legacy file->dir layout migration (sqlite)
    Db_Access          default_access; // default handle access on db_acquire()
    Db_Mismatch_Policy on_mismatch;    // schema history mismatch policy
    bool             (*seed)(db_t *db, void *ctx);
    void              *seed_ctx;
} Db_Spec;

// Register a database store once at startup (before serving requests).
Db_Id db_register(const Db_Spec *spec);
Db_Id db_find(const char *name);

// Unified acquire / release for all registered stores and ad-hoc specs.
db_t *db_acquire(Db_Id id);
db_t *db_acquire_mode(Db_Id id, Db_Access mode);
db_t *db_acquire_spec(const Db_Spec *spec, Db_Access mode);
void  db_release(db_t *db);

// Scoped RW transaction guardrail: acquire -> begin -> fn() -> commit/rollback -> release.
bool  db_with_txn(Db_Id id, bool (*fn)(db_t *db, void *ctx), void *ctx);

#endif // SRC_DB_H_
