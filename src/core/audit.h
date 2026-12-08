#ifndef CORE_AUDIT_H_
#define CORE_AUDIT_H_

// System blame protocol: every admin mutation writes one audit_logs row with
// the signed-in actor, role, request path, client IP/user-agent, severity and
// before/after JSON snapshots. Storefront activity uses customer_interactions
// instead (see shop_activity.h); audit_logs is admin-only.
#include "src/db/db.h"
#include "src/http/serve.h"

// Route plural -> real table name. The SERVE_* macros only know `#plural`
// (e.g. pos_users), while audit_logs.table_name must name the row's table.
const char *audit_table_for_plural(const char *plural);

// Snapshot one row as a JSON object (column -> string value, password/token
// columns redacted, long values truncated). NULL when the row/table is gone.
// Returned pointer is temp-allocated for the caller's request.
char *audit_snapshot(db_t *db, const char *table, const char *id);

// Best-effort id of the row just inserted by create_<singular>():
// SQLite uses last_insert_rowid; MySQL falls back to the newest row.
char *audit_last_insert_id(db_t *db, const char *table);

// INSERT into audit_logs. Returns false only when the audit row could not be
// written, so the mutation transaction can roll back (fail closed).
bool audit_log(db_t *db, Serve_Context *sc, const char *table,
               const char *record_id, const char *action,
               const char *old_values, const char *new_values,
               const char *severity);

// As audit_log(), but with an explicit actor (auth events: login/signup
// happen before the request has a cached signed-in user; logout after it).
bool audit_log_as(db_t *db, Serve_Context *sc,
                  const char *actor_id, const char *actor_role,
                  const char *table, const char *record_id,
                  const char *action, const char *old_values,
                  const char *new_values, const char *severity);

// Severity rule (INFO/WARN/CRITICAL) for a table+action pair.
const char *audit_severity_for(const char *table, const char *action);

// Source label for a request URI: POS / STORE / AUTH / APP.
const char *audit_source_for_uri(String_View uri);

// Client IP: X-Forwarded-For's first hop, else the accepted socket peer.
const char *audit_client_ip(Serve_Context *sc);

#endif // !CORE_AUDIT_H_
