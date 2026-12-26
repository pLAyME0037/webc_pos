#ifndef SRC_DB_SCHEMA_H_
#define SRC_DB_SCHEMA_H_

#include <stdbool.h>
#include "third_party/nob/nob.h"
#include "src/db/sql.h"

typedef enum {
    SCHEMA_APPLY_OK = 0,
    SCHEMA_APPLY_ERROR,
    SCHEMA_APPLY_MISMATCH,
} Schema_Apply_Status;

// Expand a raw DDL template slice for `drv` (calls drv->expand_token first).
bool schema_expand_buf(const Sql_Driver *drv, const char *src, size_t len,
                       Nob_String_Builder *out);

// Inspect Migrations, upgrade legacy (applied_at, query) history in-place,
// and apply every unresolved unit from bundled ./migrations/.
Schema_Apply_Status schema_apply_and_upgrade(db_t *db, const char *label);
Schema_Apply_Status schema_apply_and_upgrade_for(db_t *db, const char *label,
                                                 const char *mig_prefix,
                                                 bool allow_legacy_upgrade);

#endif // !SRC_DB_SCHEMA_H_
