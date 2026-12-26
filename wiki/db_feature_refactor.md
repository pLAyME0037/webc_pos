Updated Implementation Plan reflecting completed work and upcoming tasks.

```
+ Completed: 1 (Bug fixes, Postgres int binds)
+ Completed: 2 (Sql_Fields, sql_exec, MD_Columns Option B across modules)
+ Completed: 3 (Open driver registry, CRUD hooks, multi-file migrations)
+ Completed: 4 (3-layer split: schema, baseline seeds, demo CLI)
+ Completed: 5 (C-side invariants, drop triggers, C-side UUID inserts, audit cleanup)
+ Completed: 6 (Portability audit, query token expansion, strict audit zero findings)
+ Completed: 7 (Geo DB isolation)
+ Completed: 8 (Unified DB Store Registry, Pool & Guardrails)
- Next: 9 (i18n and languages UX improvement)
- Next: 10 (Roles & Permissions in DB)
- Next: 11 (Documentation & Codebase Finalization)
```

---

# Implementation Plan: WebC Refactor & Modernization

## 1: Fix Broken Code & Postgres Integer Bind Bugs `[COMPLETED]`
- Fixed `src/core/webc_template.h` trailing space macro continuations and closed `if (!has_nonempty_)` block in `SERVE_UPDATE`.
- Fixed struct initializers in `src/pos/geo.c` (`prov_fields`) and `src/pos/permissions.c` (`prm_fields`).
- Fixed inline child columns in `src/pos/pos.c`.
- Fixed duplicate `case MDW_CHOICES:` / `case MDW_TEXTAREA:` in `display/component/master_child.h.tt`.
- Fixed `SQL_MYSQL` `sort_order` update in `src/pos/product_images.c`.
- Bound integers via `SQL_I(...)` in `sale.c`, `checkout.c`, `journal.c`.

## 2: `Sql_Fields`, `sql_exec`, and `MD_Columns` (Option B) `[COMPLETED]`
- Defined `Sql_Fields` and `Sql_Field` in `src/db/sql.h`. Conversion via `sql_field_val()`.
- Implemented auto-bind statement executors: `sql_exec()`, `sql_exec0()`, `sql_exec_v()`, `sql_exec_fields()`, `sql_prepare_bind()`.
- Migrated child and master columns to `MD_Columns` (`MD_COLS_INIT`, `MD_COLS`).
- Converted 21 CRUD modules to `Sql_Fields` + `sql_exec`.

## 3: Open Driver Registry & Extensible Migrations `[COMPLETED]`
- Implemented open `Sql_Driver` registry (`sql_register_driver()`, `sql_driver_by_name()`, `sql_driver_for_dsn()`, `db_open_driver()`).
- Added extensible DDL token expansion and non-SQL migration hooks (`drv->apply_migration`, `drv->expand_token`).
- Implemented structured CRUD vtable hooks (`db_crud_*`) with SQL fallback.
- Added in-place migration upgrade (`Migrations(name, sha256, applied_at)`). Dropped legacy `financial_ledgers`.

## 4: 3-Layer Split (Schema / Baseline Seeds / Demo Seeder) `[COMPLETED]`
- Layer 1: Schema-only DDL (`migrations/0000_demo.sql`, `migrations/0001_schema.sql`). Zero table data.
- Layer 2: System baseline seeds (`src/db/seed_baseline.c`) executed inside bootstrap transaction.
- Layer 3: Demo & Geo seeder (`src/db/seed_demo.c`) gated by `WEBC_DEMO=1` or `webc seed`.

## 5: C Invariants, C-Side UUIDs, & Driver Cleanup `[COMPLETED]`
- Replaced SQL triggers with C invariants:
  - Soft-delete and restore cascades (`md_soft_delete_cascade`, `md_restore_cascade`).
  - Immutability guards on payments and ledger rows.
  - Review counters in `src/shop/shop.c` and interaction edge rows in `customer_interactions.c`.
  - Balanced double-entry and open fiscal period validation in `src/pos/journal.c`.
  - Shift review separation-of-duties in `src/pos/shifts.c`.
- Switched all creation routes to C-side UUIDs:
  - `webc_uuid()` generated before `INSERT` in `SERVE_CREATE`, `serve_notes_api()`, `product_images.c`, `stock_flow.c`.
  - Handlers updated to `create_*(db, id, values, count)`.
  - Removed `audit_last_insert_id()` from `src/core/audit.{h,c}`.
- Removed SQLite leakage from `src/db/db.{h,c}`:
  - Relocated backup restore into `src/db/driver_sqlite.c` via `drv->restore_backup`.
  - Unified connection DSN resolution on `sql_driver_for_dsn()`.
- Added runtime SQL dialect token rewriting in `src/db/sql.c`:
  - Token replacement for `@NOW_UTC`, `@NOW_PLUS_7D`, `@DIV`, `@IS_NULL_EQ`, `@INSERT_IGNORE`, `@ON_CONFLICT_IGNORE`.
  - Automatic `?` to `$N` rewriting.
  - Collapsed `q[SQL_LANG_COUNT]` in `auth.c`, `audit.c`, `i18n.c`, `user.c`, `notes.c`, `pos/*.c`.

## 6: Portability, Security Audit & Static Fixes `[CURRENT]`
- Fixed dialect syntax issues:
  - MySQL 8 `CAST(... AS SIGNED)` and Postgres `(due_date)::date` in `schema.c`.
  - Fixed subquery parenthesis syntax in `src/report/report.c` (`stock_value`).
  - Fixed column alignment in `src/pos/sale.c` (`led_pg`).
  - Fixed timestamp casting in `src/pos/stock_csv.c` movements query.
  - Initialized `drv_mysql.meta` and fixed stub syntax.
  - Added `pg_drv_column_name` and `.cast_text_type` to `drv_postgres`.
- Fixed security audit findings (`test/audit_test.py`):
  - Replaced `sprintf()` hex encoders in `src/core/sha256.c` and `src/auth/auth.c` with static table lookups.
  - Replaced `strcat`/`strncat` in `src/pos/stock_csv.c` with bound checks.
  - Escaped wildcards in `src/layout/master_child.c` using `ESCAPE '!'`.
  - Fixed file path resolution bug in `test/audit_test.py`.
- Task remaining:
  - Clear remaining `MEDIUM` findings (`dashboard.c`, `cells.c`, `checkout.c`).

## 7: Multiple database connection handlers API (Dedicated Geo Database) Isolation
- Decouple static geo admin data (16,841 rows, ~2.4 MB) from primary application database.
- Database routing:
  - Add `open_geo_db()` / `geo_db_close()` to `src/db/db.{h,c}`.
  - Target configured via `WEBC_GEO_DB` or default `<db_dir>/geo.db`.
- Schema separation:
  - Move `provinces`, `districts`, `communes`, `villages`, and `v_geo_hierarchy` to `migrations/geo/`.
  - Remove foreign key references `@REF(villages(id))` from primary schema tables (`users`, `vendors`, `stakeholders`).
  - Validate `village_id` validity in C layer via `geo_db` lookup during form writes.
- Master-detail engine adjustments:
  - Route `md_cascade_json()`, `serve_geo_villages_options()`, and geo lookup queries in `src/layout/master_child.c` to `open_geo_db()`.
  - Replace cross-database subquery `EXISTS (SELECT 1 FROM villages ...)` in `md_append_col_search()` with application-level key collection and `IN (...)` parameter binding.
- Seeding & migration pipeline:
  - Run geo schema migration and TSV batch insert into isolated geo DB only when marker table is empty.

## 9: i18n and Languages UX/UI Improvement

### Decision: `languages` table vs `dictionaries`
- **Recommended:** Keep dedicated `languages` table. It has typed columns `is_default` and `is_active`, `UNIQUE(code)`, and cascade entry in `md_cascades[]` (`src/layout/master_child.c`).
- **If moving to `dictionaries`:** Use `category = 'LANGUAGE'`, `code = 'km' | 'en'`, `label = 'ខ្មែរ' | 'English'`, and `metadata = '{"is_default":1,"is_active":1}'`. Update all of:
  - `i18n_resolve()` (`src/i18n/i18n.c`)
  - `src/pos/i18n.c` and `src/pos/translations.c`
  - `md_cascades[]` (`src/layout/master_child.c`) — cascade `dictionaries -> translations` only when `category = 'LANGUAGE'`
  - Migration backfill mapping old `lang_km`/`lang_en` IDs to new `dictionaries.id` before switching FK.

### Best Seed File Format: One Dialect-Neutral TSV (`resource/i18n.tsv`)
- Do **not** use SQL files (forces 3 dialect copies: `sqlite3`/`mysql`/`postgres`).
- Match existing `resource/geo_admin.tsv` pattern (`src/db/seed_demo.c` already bundles one TSV in `nob.c` and escapes `'`, plus `\` on MySQL via `sb_sql_text()`).
- Long format (recommended — adding a new language does not rewrite every line, git diffs stay clean):
  ```tsv
  # trans_key<TAB>lang_code<TAB>trans_value
  auth.submit	en	Sign in
  auth.submit	km	ចូល
  shop.name	en	Delina Cafe
  shop.name	km	ហាង Delina Cafe
  ```
- Escape rules: encode `\`, `\t`, `\n`, `\r` as `\\`, `\t`, `\n`, `\r`. Decode on load.
- Sort deterministically by `(trans_key, lang_code)` so git diffs stay minimal.

### Safe Sync & Disk Export Rules
- **Startup sync (new `src/db/seed_i18n.c`, NOT in `migrations/`):**
  - Run inside bootstrap transaction in `src/db/db.c` for all deployments (do **not** gate on `WEBC_DEMO` or empty `currencies`).
  - Gate on stored SHA-256 of `resource/i18n.tsv` (e.g. `system_configs` row `sys.i18n_seed_sha256`).
  - Insert missing `(language_id, trans_key)` rows only (`@INSERT_IGNORE ... @ON_CONFLICT_IGNORE`). Never overwrite operator-edited `trans_value` in prod.
  - Never auto-hard-delete rows absent from TSV. If removal is needed, mark explicit tombstone column/flag (e.g. `D\t<key>\t<lang>` row in TSV -> soft-delete `deleted_at` only if not operator-modified).
- **Dev export (never run in prod):**
  - Never let normal HTTP requests write `resource/i18n.tsv` in production (read-only FS, race between coroutines, dirty tree).
  - Gate auto-export on `webc_dev_mode()` (`WEBC_DEV=1`) **or** add CLI command `webc i18n export` / `webc i18n diff` in `src/webc.c` (same pattern as `webc seed`).
  - Write atomically: write temp file -> `rename()` over `resource/i18n.tsv`.
  - Rebuild (`./build/bin/nob`) re-bundles `resource/i18n.tsv` into `build/bundle.h`.
  - Update `i18n_report_missing()` (`src/i18n/i18n.c`) and `test/diag_test.py` to point at `resource/i18n.tsv`.
- **Raise row cap:** `I18N_MAX_ROWS 512` in `src/i18n/i18n.c` silently truncates keys (`LIMIT 512`). Switch to dynamic array or raise cap + log warning when hit.
- **Cross-request cache (optional):** Cache resolved rows per language with a `g_i18n_version` counter bumped on any `/pos/i18n` or `/pos/translations` write.

### Corrected Insert/Update Workflow
1. Enter `trans_key` (required, non-empty, validate `[A-Za-z0-9._-]+`).
2. Render one input per active language (`km`, `en`, ...).
3. Submit once: inside a single DB transaction, for each non-empty value, upsert `(language_id, trans_key, trans_value)` (resolving `lang_code -> language_id` first; reject duplicates on create with HTTP 409).
4. Optional `WEBC_DEV=1`: write sorted `resource/i18n.tsv` atomically after commit.
5. Soft-delete on a key stamps `deleted_at` across all its language rows inside the same transaction.

### New UI component for `master_child`: Dynamic Pivoted Cells
- Do **not** push dynamic languages into static `MD_Column.subcols[]` — `md_col_slot()` assumes fixed compile-time count, and mutating static `MD_Columns` leaks state across requests.
- Add pivot metadata on `MD_MasterRow` (same pattern as `implode` lines in `src/layout/master_child.h`). Load active languages once per request; pivot `translations` by `trans_key` in C (portable across SQLite/MySQL/Postgres; no dialect-specific pivot SQL).
- Two cell render styles (new templates under `display/component/`):
  - **Matrix (`table` inside cell)** — best for `<= 4` languages on desktop (`md:`):
    ```text
    | Languages   |
    | km   | en   |
    | គ    | AA   |
    ```
  - **KV Stack (`stack` inside cell)** — best default for mobile and `> 4` languages:
    ```text
    | Languages   |
    | km | កក     |
    | en | AA     |
    ```
  - Render matrix on `md:` and auto-collapse to KV stack under `md:` (`hidden md:table` / `md:hidden grid grid-cols-[auto_1fr]`). Avoids horizontal overflow and keeps `data-label` mobile cards intact.
- Search support: extend `md_append_col_search()` (`src/layout/master_child.c`) with an `EXISTS` subquery against `translations.trans_value` (same pattern as FK label search).
- Add `crud_contract_test.py` coverage if create/edit form shape changes.

---

## 10: Roles & Permissions Fully Controlled in DB (Revised)

### Schema: Keep `system_configs` Intact, Add Normalized Route Tables
Add as a **new migration** (e.g. `migrations/0002_route_rbac.sql`) so `test/golden/0001_schema.sql` stays intact unless intentionally updated together.

```sql
-- Keep system_configs unchanged (preserves json_payload, pos.theme, tests).

-- One row per registered route policy (matches route.c + auth.c + sidebar + telescope).
CREATE TABLE IF NOT EXISTS app_routes (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    path_prefix @KEY(191) NOT NULL UNIQUE,   -- e.g. '/pos/users' (no trailing slash except '/')
    match_kind @KEY(16) NOT NULL DEFAULT 'PREFIX'
        CHECK (match_kind IN ('EXACT', 'PREFIX', 'ID_ACTION')),
    access_level @KEY(16) NOT NULL DEFAULT 'ADMIN'
        CHECK (access_level IN ('PUBLIC', 'AUTH', 'ADMIN')),
    require_mode @KEY(8) NOT NULL DEFAULT 'ANY'
        CHECK (require_mode IN ('ANY', 'ALL')),
    group_dict_id @ID NULL @REF(dictionaries(id) ON DELETE RESTRICT), -- category = 'NAV_GROUP'
    title_key @KEY(191) NOT NULL,            -- i18n key, e.g. 'nav.Users'
    icon_svg TEXT NULL,                      -- optional sidebar SVG path
    sort_order @INT NOT NULL DEFAULT 0,
    is_enabled @INT NOT NULL DEFAULT 1 CHECK (is_enabled IN (0, 1)),
    is_locked @INT NOT NULL DEFAULT 0 CHECK (is_locked IN (0, 1)),   -- 1 = cannot disable/delete
    show_in_nav @INT NOT NULL DEFAULT 1 CHECK (show_in_nav IN (0, 1)),
    dev_only @INT NOT NULL DEFAULT 0 CHECK (dev_only IN (0, 1)),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL
);

-- M:N join: one route can require many permissions (same shape as role_permissions).
CREATE TABLE IF NOT EXISTS route_permissions (
    id @ID PRIMARY KEY DEFAULT @UUID_DEFAULT,
    route_id @ID NOT NULL @REF(app_routes(id) ON DELETE RESTRICT),
    permission_id @ID NOT NULL @REF(permissions(id) ON DELETE RESTRICT),
    created_at @TS_DEFAULT,
    updated_at @TS_DEFAULT,
    deleted_at @TS_NULL,
    UNIQUE(route_id, permission_id)
);

CREATE INDEX @IF_NOT_EXISTS idx_route_perms_route ON route_permissions(route_id, deleted_at);
CREATE INDEX @IF_NOT_EXISTS idx_route_perms_perm ON route_permissions(permission_id, deleted_at);
```

Notes:
- Use `@ID` for all FKs, `@KEY(191)` only for indexed unique strings, `--` for SQL comments.
- Enforce `CHECK` values in C handlers too (MariaDB parses and ignores some `CHECK` constraints).
- Route policy seed rows belong in **Layer 2 baseline** (`seed_route_policy_run()` or `baseline`), never `WEBC_DEMO` — production needs routes and permissions with demo off.

### Move `pos.shop_name` to `translations`
1. Seed `shop.name` in `resource/i18n.tsv` for `km` and `en`.
2. Update `shop_name()` (`src/shop/shop.c` — check callers) and `report_shop_name()` (`src/report/report.c`) to call `tr("shop.name", "Delina Cafe")` instead of querying `system_configs`.
3. Keep `legacy_name_for_query()` in `src/db/schema.c` untouched (only maps old pre-Phase-4 DB history).
4. Optional transition: remove `sd-cfg-shop-name` from baseline seeds after updating `test/pos_test.py` (which currently pins `sd-cfg-shop-name` and `pos.shop_name`).

### Policy Engine & Single Source of Truth
C handlers stay registered statically in `src/http/route.c` (DB cannot invent C function pointers). DB owns **policy** and replaces 4 duplicated lists:
1. `auth_guarded_uri()` (`src/auth/auth.c`)
2. `perm_rules[]` (`src/auth/auth.c`)
3. `nav_items_add(...)` (`display/component/sidebar.h.tt`)
4. `tel_routes[]` (`src/layout/header.c`)

Required runtime invariants:
- **Longest-prefix match on path boundary:** Sort loaded `app_routes` by `strlen(path_prefix) DESC, path_prefix ASC`. Match `uri == p || (uri starts with p + '/')`. Fixes shadowing (`/pos/finance/periods` vs `/pos/finance`, `/pos/stocks/provenance` vs `/pos/stocks`).
- **Fail closed:**
  - DB/policy load error -> deny guarded routes (500/503), never allow.
  - `is_enabled == 0` or (`dev_only == 1 && !webc_dev_mode()`) -> return `404` (matches current `/pos/receive` behavior).
  - `access_level == 'ADMIN'` with no active `route_permissions` -> deny (`403`) unless explicitly whitelisted (e.g. `/dashboard`, `/pos/deliveries`) — or seed a marker permission / explicit `perm_mode = 'OPEN_TO_LEVEL'`.
- **Self-lockout guard (enforced in C):**
  - Routes with `is_locked = 1` (`/login`, `/logout`, `/lang`, `/dashboard`, `/pos/roles`, `/pos/permissions`, `/pos/routes`) cannot be disabled (`is_enabled = 0`), soft-deleted, or have their access level downgraded.
  - Reject removing `SD.USER.MGMT` from the last active role holding it (prevents admin bricking).
  - Static assets (`/css/`, `/js/`, `/resource/`, `/favicon.ico`) bypass DB policy lookup completely.
- **Fix `auth_resolve()` (`src/auth/auth.c`) first:**
  - Remove `LIMIT 1` role cutoff; join all live `user_roles` -> `roles` -> `role_permissions` -> `permissions` for `u.id` (still keep primary `role`/`role_code` for dashboard dispatch via deterministic `ORDER BY`).
  - Replace fixed `char perms[640]` with dynamic `String_Builder` (or heap list freed/temp-allocated per request) so grants never silently truncate.
- **In-memory cache + invalidation:**
  - Load `app_routes` + `route_permissions` into one read-only snapshot struct (`Route_Policy_Cache`).
  - Invalidate (`policy_reload()` / bump version) inside post-commit hook of `/pos/routes`, `/pos/route_permissions`, `/pos/roles`, `/pos/permissions`, `/pos/role_permissions`, `/pos/user_roles` handlers.
  - Note: single-process safe (coroutine server). Multi-process deployments need a DB version row (`sys.policy_version`) checked periodically.
- **HTTP method:** Keep prefix-level gating by default (so `/pos/stocks/import/apply` inherits `/pos/stocks`). Add optional `method` column (`*`, `GET`, `POST`, `PUT`, `DELETE`) only if read/write split per route is needed later.
- **Cascade & Audit:**
  - Add `app_routes -> route_permissions` to `md_cascades[]` (`src/layout/master_child.c`).
  - Add `pos_routes -> app_routes` and `pos_route_permissions -> route_permissions` to `audit_tables[]` (`src/core/audit.c`).
  - Mark `app_routes` and `route_permissions` as `critical_table` in `audit_severity_for()` (`CRITICAL` on delete, `WARN` on update).
  - Route toggle endpoint must be `POST` only (never `GET`), gated by `SD.USER.MGMT` (or new `SD.ROUTE.MGMT`).

---

## Rollout Order & Verification

1. Fix `auth_resolve()` multi-role query + dynamic `perms` buffer (`src/auth/auth.c`).
2. Add `resource/i18n.tsv` + `src/db/seed_i18n.c` (hash-gated, non-destructive upsert) + `webc i18n export`; update `nob.c`, `src/i18n/i18n.c`, `test/diag_test.py`.
3. Move `pos.shop_name` -> `shop.name` in `translations`; update `shop_name()`, `report_shop_name()`, `test/pos_test.py`.
4. Add pivoted matrix/KV-stack cell renderers in `master_child` + `EXISTS` search.
5. Add `migrations/0002_route_rbac.sql` (`app_routes`, `route_permissions`), baseline seed rows, `Route_Policy_Cache`, and wire `auth_gate()`, `perm_gate()`, `sidebar.h.tt`, and `tel_routes` (`src/layout/header.c`) to it.
6. Add `/pos/routes` master page + `route_permissions` child tab (with `is_locked` guard + audit entries + cascade).
7. Update `test/pos_test.py` (table count, `shop_name`, replace regex scrape of `perm_rules[]`/`nav_items_add` with DB-vs-policy checks) and `test/role_test.py` (toggle `is_enabled = 0` -> 404, locked route -> 400/403, multi-role user union of grants).

## 11: Documentation & Codebase Finalization
- Delete obsolete `test/test_endpoints.sh`.
- Remove `sql_lang_t` enum, `SQL_LANG_COUNT`, and `db->lang` once all code paths rely on `Sql_Driver` metadata and dynamic rewriting.
  - Requires collapsing remaining `q[SQL_LANG_COUNT]` / `q[db->lang]` tables in 23 `src/pos/*.c` files (`alerts.c`, `categories.c`, `config.c`, `customers.c`, `deliveries.c`, `fifo.c`, `geo.c`, `i18n.c`, `journal.c`, `order_items.c`, `orders.c`, `org.c`, `payments.c`, `permissions.c`, `pos.c`, `products.c`, `roles.c`, `shifts.c`, `stock_flow.c`, `stocks.c`, `translations.c`, `user_roles.c`, `variants.c`).
- Update `wiki/` documentation:
  - Multi-database architecture (`Db_Spec` store registry, Primary DB vs Geo DB, `DB_ACCESS_RO` guardrails).
  - Open driver registration API for SQL and NoSQL engines.
  - System reference lookup structure via `dictionaries`.
  - Seeding conventions and migration lifecycle.
- Run complete test verification:
  - `./build/bin/nob`
  - `SKIP_BUILD=1 ./test/run.sh`
  - `python3 test/audit_test.py --static-only --strict`




