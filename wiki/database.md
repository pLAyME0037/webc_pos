# Database

How dialects, registered stores, pooling, migrations, and guardrails work.

## Choosing a dialect and a database

Environment resolution happens once in `main()` (`src/webc.c`) before
anything touches a database, registering stores via `db_register()`:

| Variable | Role | Precedence |
|---|---|---|
| `WEBC_DEFAULT_SQL` | pin the dialect: `SQLITE3` / `MYSQL` / `POSTGRES` (case-insensitive). Overrides prefix detection | wins over the prefix, dialect only |
| `WEBC_DB` | full primary DSN or file path (tests, alternate instances) | wins for primary location |
| `WEBC_CONNECTION_STRING` | raw DSN, read only when `WEBC_DB` is unset | fallback |
| `WEBC_DEFAULT_DSN` | **compiled-in** constant above `main()` in `src/webc.c` — edit it and rebuild to point the binary somewhere else permanently (e.g. the `mysql:` DSN) | fallback to env |
| `WEBC_GEO_DB` | full DSN or file path for the isolated geo store (`DB_GEO`) | defaults to `<primary_dir>/geo.db` |
| `WEBC_ALLOW_REBUILD` | set to `1` to allow `.bak` backup+rebuild on migration mismatch for `DB_PRIMARY` | default `0` (abort); never applies to `DB_GEO` |
| `WEBC_DEMO` | set to `1` to seed demo rows (`seeds/demo.<dialect>.sql`) on bootstrap | default off (`webc seed` sets it) |
| *(none)* | nothing — **no connection is ever attempted**, DB routes answer "no database configured" | no default |

`sql_driver_for_dsn()` (`src/db/sql.c`) picks the driver from the registered
`Sql_Driver` list:

1. Explicit DSN prefix (`sqlite:`, `mysql:`, `postgres:`, or any registered driver's `dsn_prefix`).
2. If no prefix is present and `WEBC_DEFAULT_SQL` is set → `sql_driver_by_name(WEBC_DEFAULT_SQL)`.
3. Otherwise → SQLite (`"sqlite"`).

The driver receives the DSN with its prefix stripped.

| `WEBC_DB` | Dialect | Driver |
|---|---|---|
| unset, `WEBC_DEFAULT_DSN` also empty | — | no connection attempted |
| unset, `WEBC_DEFAULT_DSN` set (e.g. `~/sqlite3/webc_c/db`) | SQLite | bundled amalgamation (3.54.1); leading `~/` expands to `$HOME` |
| `/tmp/x.db` | SQLite | bundled amalgamation |
| `mysql:user=root;password=;database=webc;socket=/run/mysqld/mysqld.sock` | MySQL/MariaDB | libmariadb |
| `postgres:...` | PostgreSQL | **stub — fails with a clear message** |
| `WEBC_DEFAULT_SQL=MYSQL` + prefix-less spec | MySQL/MariaDB | pin applies to prefix-less DSN |

### Unified Store Registry (`Db_Spec`)

Databases are registered at startup via `db_register(const Db_Spec *spec)`
instead of hardcoding fields on a global config struct:

- **`DB_PRIMARY` (`"primary"`):** `mig_prefix = ""`, `pooled = true`,
  `prepare_layout = true`, `default_access = DB_ACCESS_RW`,
  `on_mismatch = DB_MISMATCH_REBUILD_BACKUP` when `WEBC_ALLOW_REBUILD=1` else
  `DB_MISMATCH_ABORT`, `seed` runs Layer 2 (`seed_baseline_run`) + gated Layer 3
  (`seed_demo_run`).
- **`DB_GEO` (`"geo"`):** `mig_prefix = "geo/"`, `pooled = true`,
  `prepare_layout = false`, `default_access = DB_ACCESS_RO`,
  `on_mismatch = DB_MISMATCH_ABORT` (always fails closed), `seed` runs
  `seed_geo_run` (`resource/geo_admin.tsv`).
- **Ad-hoc stores:** `db_acquire_spec(spec, mode)` opens an unpooled handle
  using the same `Db_Spec` verification pipeline; `db_release()` destroys it.

**The design is one server per process.** This API is opt-in and no
production code calls it — nothing in `webc` opens a second SQL server by
design; every pool slot opens the same primary DSN.

### Why SQLite is the default dialect

It needs no server, no credentials and no daemon, so a clone builds and runs
against a file with no server setup. Everything else is opt-in through one
variable — and if nothing is configured at all, no connection is attempted
rather than guessing a path.

### Postgres: honest stub

`src/db/driver_postgres.c` is a complete `Sql_Driver` vtable in which every
function fails:

```c
static bool pg_drv_open(db_t *db, const char *dsn) {
    (void) dsn;
    if (db) snprintf(db->err, sizeof(db->err), "postgres driver is not implemented yet");
    return false;
}
```

The dialect is **first-class everywhere else** — `q[]` query tables have a
`[SQL_POSTGRES]` entry, `migrations_table_sql[SQL_POSTGRES]` exists, every
migration directory has a `postgres.sql`. Only the wire protocol is missing.

This is deliberate, and the alternative was worse: dropping Postgres from the
schema layer would mean rewriting the whole query table when it is implemented,
and pretending it connects would fail somewhere obscure. Failing in
`db_open()` with a sentence naming the problem is the cheapest possible
mistake. See [decisions.md](decisions.md) D4.

## The driver interface — `src/db/sql.h`

One vtable, four functions, plus column access:

```c
open / close / prepare / step / finalize / column_text
```

`sql.h` gives callers a dialect-neutral statement API — `db_t`, `sql_stmt`,
`sql_step()` returning `SQL_ROW`/`SQL_DONE`/`SQL_ERROR` — so feature code never
branches on dialect for reads. Dialect differences are confined to:

- `driver_*.c`
- `migrations_table_sql[]`
- `migrations/<name>/{sqlite3,mysql,postgres}.sql`
- the `[SQL_*]` entries in per-file query tables

| Driver | Lines | Notes |
|---|---|---|
| `driver_sqlite.c` | 172 | bundled, `third_party/sqlite-amalgamation-3540100` |
| `driver_mysql.c` | 481 | libmariadb, found via `pkg-config` at build time; **optional** - built as a stub when the host lacks libmariadb (see the feature gateway in [architecture.md](architecture.md)) |
| `driver_postgres.c` | 101 | stub |

### MySQL porting idioms

- `mysql_drv_open()` sets `sql_mode PIPES_AS_CONCAT` once per connection, so
  `a || b` concatenates like in the SQLite dialect (verified: no
  mysql-dialect SQL uses `||` as logical OR). Seed files stay line-for-line
  ports: `INSERT IGNORE`, `DATE_SUB(UTC_TIMESTAMP(), INTERVAL n DAY)` for
  `strftime`, `LPAD` for `printf`, and comma-joins where MySQL's JOIN
  precedence would reject `FROM a, b JOIN c ON ... a.x` (the `ON` cannot see
  `a`).
- The naive `;` splitter in `driver_mysql.c` has one contract: **no `;`
  inside comments or string literals** — a `;` in a comment splits the
  statement in half.
- The dialect is **optional at build time**: `nob.c`'s feature gateway
  compiles `driver_mysql.c` as a stub when the host has no libmariadb, and a
  `mysql:` DSN then fails at `db_open()` with "mysql support not compiled
  in" (the same shape as the postgres stub). Nothing else in webc changes.
- `0004_seed_pos/mysql.sql` carries the real seed data: missing test coverage
  must not strip data from a dialect. Its Postgres twin stays comment-only
  (stub driver).

## The pool

```c
#define DB_POOL_SIZE 8                          // src/db/db.h
db_t *db_acquire(Db_Id id);                     // uses spec->default_access
db_t *db_acquire_mode(Db_Id id, Db_Access mode);// explicit DB_ACCESS_RO / RW
void  db_release(db_t *db);                     // pooled -> sanitize & return; else destroy
bool  db_with_txn(Db_Id id, bool (*fn)(db_t *db, void *ctx), void *ctx);
```

Every pooled store (DB_PRIMARY, DB_GEO) owns its own lazy pool of up to
DB_POOL_SIZE slots:

- Lazy & latched: nothing connects at startup (serve.c does not warm
  pools). Slot 0 opens on first db_acquire(); a first-ever open or schema
  failure latches the store dead for the process (NULL -> 500, no retry storm).
- Burst fallback: when all DB_POOL_SIZE slots are checked out, a
  transient unpooled connection is opened and destroyed by db_release().
- Guardrails on handle & release:
  DB_ACCESS_RO: default for DB_GEO and usable on any store.
  sql_prepare() blocks non-SELECT/WITH statements and stacked/write
  keywords (sql_query_is_read_only()); sql_exec_script(),
  sql_txn_begin(), and db_crud_{insert,update,delete} refuse writes;
  SQLite additionally enforces PRAGMA query_only = ON. Geo admin write
  handlers explicitly elevate with db_acquire_mode(DB_GEO, DB_ACCESS_RW).
  Sanitization on db_release(): open txn_depth is rolled back; leaked
  prepared statements (db->open_stmts > 0 across all drivers, plus driver
  has_open_stmts) recycle the slot; handle resets to DB_ACCESS_RO.
- Schema verification runs once per store (or per (drv, dsn, mig_prefix)
  for ad-hoc db_acquire_spec()).

## Migrations

### Layout

```
migrations/
  0000_demo.sql         # Layer 1: demo schema (tables only)
  0001_schema.sql       # Layer 1: portable POS + finance schema (tokens @ID, @KEY, ...)
  geo/
    0001_geo.sql        # Layer 1 (geo store): provinces, districts, communes, villages
seeds/
  baseline.<dialect>.sql  # Layer 2: currencies, dictionaries, COA, i18n, tax/NSSF, perms
  demo.<dialect>.sql      # Layer 3: demo tenant/users/products (gated on WEBC_DEMO=1)
resource/
  geo_admin.tsv           # Layer 3 (geo store): static Cambodia admin hierarchy
```

nob.c walks ./migrations and bundles all .sql/.json files into
build/bundle.h. src/db/schema.c (schema_apply_and_upgrade_for) resolves
each migration unit matching the store's mig_prefix, expands portable DDL
tokens (@ID, @KEY(N), @TS_DEFAULT, @UUID_DEFAULT, @DIV, ...), and
verifies SHA-256 checksums against Migrations(name, sha256, applied_at).
Legacy (applied_at, query) databases are upgraded in place for stores with
prepare_layout = true.

### The history table

```sql
CREATE TABLE IF NOT EXISTS Migrations (
    name       VARCHAR(191) PRIMARY KEY,   -- TEXT on sqlite/postgres
    sha256     VARCHAR(64) NOT NULL,
    applied_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP
);
```

### The open sequence

`create_schema_status()`:

```
schema verified already for (lang, DSN)?  -- yes: skip straight to a fresh conn
migration_files_load(lang)     -- read the three files, cache per dialect
sql_txn_begin()
exec migrations_table_sql[]    -- ensure Migrations exists (+ LONGTEXT widen)
SELECT query FROM Migrations
compare stored vs current files, order-independent
  more in DB than in code   → ERROR "Database scheme is too new..."
  a stored string differs   → SCHEMA_HISTORY_MISMATCH
  pending                   → apply them all now
sql_txn_commit()
```

**Everything runs in one transaction.** Two consequences, both encoded as
comments in `db.c`:

1. Migration files must not contain `PRAGMA` statements — SQLite rejects
   `journal_mode`/`synchronous` changes inside a transaction. Connection
   PRAGMAs (`cache_size`, `temp_store`, `mmap_size`, `foreign_keys`, ...)
   run in `sqlite_drv_open()` — at open time, before any transaction.
2. A failure commits nothing; there is no partially-migrated state.

Set `WEBC_TRACE_MIGRATION_QUERIES=1` to print each migration's SQL as it
applies.

### When history mismatches: rebuild, keep the data

```c
if (status == SCHEMA_HISTORY_MISMATCH && attempt == 0) {
    db_backup_and_reset(dsn);       // dsn = this connection's own DSN,
                                    // db → db.bak (+ wal/shm), close first
    // fresh db created and migrated from migrations[]
    db_restore_from_backup(...)     // copy shared tables/columns
}
```

The recipe, verbatim from the comment at `db.c:349`:

1. `db` → `db.bak` (old file, untouched)
2. fresh db is created and migrated from `migrations[]`
3. every table/column **both** databases share is copied from `db.bak` into the
   new schema

What it tolerates, each logged as `INFO:`:

- backup table with no counterpart → skipped
- table sharing no columns → skipped
- more than `MAX_TABLE_COLS` columns, or more tables than the array holds →
  refused with an explicit error rather than a partial copy

What it does **not** cover:

- **SQLite only.** `db_restore_from_backup()` takes a `sqlite3*`, so a
  history mismatch on MySQL/MariaDB is not auto-repaired.
- `db.bak` is overwritten on the next mismatch — keep a copy if it matters.

### Migration ordering note

`0001_notes` deliberately has **no `REFERENCES` clause** on `notes.user_id`:
the `users` table does not exist until `0002_users`. The comment in the file
says so. Cross-table integrity between the two is therefore not enforced by
the schema.

### IDs

```sql
id VARCHAR(36) PRIMARY KEY DEFAULT (UUID())          -- sqlite/mysql
id TEXT PRIMARY KEY DEFAULT (gen_random_uuid()::text) -- postgres
```

IDs are **text**, not integers. `parse_uri_id()` in `route.c` tags an
all-digits segment as `ID_INT` so a legacy integer-keyed table still routes;
everything else flows through as text. See [architecture.md](architecture.md).

### Golden files

`test/golden/` pins the `sqlite3.sql` files **byte for byte**. Existing
databases hold those exact strings in `Migrations.query`, so editing a
`sqlite3.sql` that has already shipped is a history mismatch for every user of
that database — which is precisely why the golden test exists. See
[testing.md](testing.md).

The rule when a shipped migration *must* be edited: amend the golden to the
new bytes **in the same commit** — the alternative (moving the change into a
new numbered migration) is only correct when no deployed database carries the
old bytes. `0003_pos_eshop` was amended this way on 2026-11-05: the
`v_geo_hierarchy` view added by `ff4fc0ed` already sits in the live database's
history, so a new `0012` migration would have forced a D5 rebuild of every
existing database instead of a golden re-pin.

## Things that will bite you

| | |
|---|---|
| Editing a shipped migration file (without re-pinning `test/golden/`) | `SCHEMA_HISTORY_MISMATCH` (`DB_MISMATCH_ABORT` fails closed unless `WEBC_ALLOW_REBUILD=1` on primary) |
| Writing on a `DB_GEO` handle without `DB_ACCESS_RW` | rejected (`DB_GEO` defaults to `DB_ACCESS_RO`) |
| `PRAGMA` inside a migration file | fails — it runs inside a transaction |
| Root migration subdir starting with a non-digit (e.g. `foo/001.sql`) | skipped by root scope; only matched when a store registers `mig_prefix = "foo/"` |
| Pool failure | latched for the process — one log line, then `NULL` → 500, no retry storm |
| Postgres | `db_open()` fails with "postgres driver is not implemented yet" |
