Updated plan reflects Part 1 bug fixes, Step 9a seed registry/i18n sync, and Step 9b remaining.

```markdown
# Implementation Plan: WebC Refactor & Modernization

+ Completed: 1 (Bug fixes, Postgres int binds)
+ Completed: 2 (Sql_Fields, sql_exec, MD_Columns Option B across modules)
+ Completed: 3 (Open driver registry, CRUD hooks, multi-file migrations)
+ Completed: 4 (3-layer split: schema, baseline seeds, demo CLI)
+ Completed: 5 (C-side invariants, drop triggers, C-side UUID inserts, audit cleanup)
+ Completed: 6 (Portability audit, query token expansion, strict static audit: 0 findings)
+ Completed: 7 (Geo DB isolation)
+ Completed: 8 (Unified DB Store Registry, Pool & Guardrails + RO fixes)
~ In Progress: 9 (9a done: Seed Registry + TSV engine + i18n.tsv + CLI; 9b next: UX + dev auto-export hooks)
- Next: 10 (Roles & Permissions in DB)
- Next: 11 (Documentation & Codebase Finalization)

---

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
- Switched primary creation routes to C-side UUIDs:
  - `webc_uuid()` generated before `INSERT` in `SERVE_CREATE`, `serve_notes_api()`, `product_images.c`, `stock_flow.c`.
  - Handlers updated to `create_*(db, id, values, count)`.
  - Removed `audit_last_insert_id()` from `src/core/audit.{h,c}`.
- Removed SQLite leakage from `src/db/db.{h,c}`:
  - Relocated backup restore into `src/db/driver_sqlite.c` via `drv->restore_backup`.
  - Unified connection DSN resolution on `sql_driver_for_dsn()`.
- Added runtime SQL dialect token rewriting in `src/db/sql.c`:
  - Token replacement for `@NOW_UTC`, `@NOW_PLUS_7D`, `@DIV`, `@IS_NULL_EQ`, `@INSERT_IGNORE`, `@ON_CONFLICT_IGNORE`.
  - Automatic `?` to `$N` rewriting.
  - Collapsed `q[SQL_LANG_COUNT]` in `auth.c`, `audit.c`, `i18n.c`, `user.c`, `notes.c`, and selected `pos/*.c`.

## 6: Portability, Security Audit & Static Fixes `[COMPLETED]`
- Fixed dialect syntax issues:
  - MySQL 8 `CAST(... AS SIGNED)` and Postgres `(due_date)::date` in `schema.c`.
  - Fixed subquery parenthesis syntax in `src/report/report.c` (`stock_value`).
  - Fixed column alignment in `src/pos/sale.c` (`led_pg`).
  - Fixed timestamp casting in `src/pos/stock_csv.c` movements query.
  - Replaced raw SQLite syntax in `src/pos/stock_csv.c` (`@DIV`, `@IS_NULL_EQ`, `@NOW_UTC`).
  - Initialized `drv_mysql.meta` and fixed stub syntax.
  - Added `pg_drv_column_name` and `.cast_text_type` to `drv_postgres`.
- Fixed security audit findings (`test/audit_test.py --static-only`: 0 findings):
  - Replaced `sprintf()` hex encoders in `src/core/sha256.c` and `src/auth/auth.c` with static table lookups.
  - Replaced `strcat`/`strncat` in `src/pos/stock_csv.c` with bound checks.
  - Escaped wildcards in `src/layout/master_child.c` using `ESCAPE '!'`.
  - Fixed file path resolution bug in `test/audit_test.py`.
- Note: Residual legacy code items handled opportunistically during upcoming steps.

## 7: Dedicated Geo Database Isolation `[COMPLETED]`
- Decoupled static geo admin data (16,841 rows, ~2.4 MB) from primary application database.
- Schema separation: `provinces`, `districts`, `communes`, `villages`, `v_geo_hierarchy` moved to `migrations/geo/0001_geo.sql`.
- Removed `@REF(villages(id))` FKs from primary schema (`users`, `vendors`, `stakeholders`).
- Added C-layer `geo_village_valid()` validation on form writes.
- Routed `md_cascade_json()`, `serve_geo_villages_options()`, and geo lookups in `src/layout/master_child.c` to `DB_GEO`.
- Replaced cross-DB subquery in `md_append_col_search()` with app-level ID collection and `IN (...)` binding.

## 8: Unified DB Store Registry, Pool & Guardrails `[COMPLETED]`
- Implemented `Db_Spec` store registry (`db_register()`, `db_find()`, `db_acquire()`, `db_acquire_mode()`, `db_release()`, `db_with_txn()`).
- Added connection pooling (`DB_POOL_SIZE`), transaction-leak rollback, and statement-leak recycling.
- Added `DB_ACCESS_RO` enforcement via `sql_query_is_read_only()` and driver `set_read_only()`.
- Hardened latent bugs found during audit:
  - `auth_gate()` (`src/auth/auth.c`) fails closed when `au` or `au->user_type` is `NULL`/empty.
  - Switched read-only `DB_GEO` acquisitions to `DB_ACCESS_RO` in `src/auth/auth.c`, `src/pos/geo.c`, and `src/layout/master_child.c`.

## 9: Generic Seed Registry + i18n TSV Sync & UX `[IN PROGRESS]`

### Decision: Keep `languages` table
- Dedicated `languages` table kept (typed `is_default` and `is_active`, `UNIQUE(code)`, cascade in `md_cascades[]`).

### 9a: Seed Registry, TSV Engine, `resource/i18n.tsv`, & Dynamic `i18n.c` `[DONE]`
- **Generic Seed Registry (`src/db/seed.{h,c}` — mirrors `src/db/db.{h,c}`):**
  - Per-seed `modes` bitmask: `SEED_ONCE | SEED_DEV | SEED_DEMO | SEED_CLI` (no global enum).
  - Explicit gates: `SEED_GATE_NONE`, `SEED_GATE_EMPTY_SQL` (used by `baseline`, `demo`, `geo` since `geo.db` has no `system_configs`), `SEED_GATE_SHA256` (used by `DB_PRIMARY` TSV seeds).
  - Registry/runner API: `seed_register()`, `seed_find()`, `seed_count()`, `seed_at()`, `seed_run_store()`, `seed_run_one()`, `seed_export()`, `seed_diff()`.
  - Shared helpers: `seed_load_source()` (disk-first in `WEBC_DEV=1`, bundle-first in prod), `seed_exec_dialect_sql()`, `seed_sha_get()` / `seed_sha_set()`, `seed_tsv_iter()`, `seed_tsv_escape_append()`, `seed_tsv_write_atomic()`.
- **Registered seed specs:**
  - `seed_spec_baseline` (`DB_PRIMARY`, `SEED_ONCE | SEED_CLI`, `EMPTY_SQL`) in `src/db/seed_baseline.c`.
  - `seed_spec_demo` (`DB_PRIMARY`, `SEED_DEMO | SEED_CLI`, `EMPTY_SQL`) and `seed_spec_geo` (`DB_GEO`, `SEED_ONCE | SEED_CLI`, `EMPTY_SQL`, `./resource/geo_admin.tsv`) in `src/db/seed_demo.c`.
  - `seed_spec_i18n` (`DB_PRIMARY`, `SEED_ONCE | SEED_DEV | SEED_CLI`, `SHA256` key `sys.i18n_seed_sha256`, `./resource/i18n.tsv`) in `src/db/seed_i18n.c`.
- **Safe sync rules for `resource/i18n.tsv`:**
  - Long format sorted by `(trans_key, lang_code)`: `trans_key<TAB>lang_code<TAB>trans_value`.
  - Escape `\\`, `\t`, `\n`, `\r`; decode on load.
  - Non-destructive `@INSERT_IGNORE ... @ON_CONFLICT_IGNORE` (never overwrites operator edits).
  - Tombstones `D<TAB>trans_key<TAB>lang_code` soft-delete only unmodified rows (`updated_at = created_at`).
- **CLI & bundle integration:**
  - `src/webc.c`: `primary_seed_cb()` / `geo_seed_cb()` delegate to `seed_run_store()`.
  - CLI: `webc seed` (backward compatible demo + geo), `webc seed list`, `webc seed run <name> [--force]`, `webc seed export <name> [path]`, `webc seed diff <name> [path]`.
  - `nob.c`: bundle `./resource/i18n.tsv`.
  - `src/i18n/i18n.c`: replaced fixed `I18N_MAX_ROWS 512` with dynamic `rows`/`drows` arrays; updated `i18n_report_missing()` warning path to `resource/i18n.tsv` (and updated `test/diag_test.py`).
  - Defined `i18n_dev_export_if_enabled()` in `src/db/seed_i18n.c` (atomic temp-file + `rename()` write, gated on `WEBC_DEV=1`).

### 9b: Auto-Export Hooks, Insert/Update Workflow, & Pivoted UI `[NEXT]`
- **Wire dev auto-export post-commit (never run in prod):**
  - Call `i18n_dev_export_if_enabled()` after commit on `/pos/translations/*` and `/pos/i18n/*` writes when `WEBC_DEV=1`.
  - Note: prod continues to use explicit `webc seed export i18n` / `webc seed diff i18n`.
  - Optional: add `g_i18n_version` cache invalidation counter if cross-request caching is added.
- **Corrected Insert/Update Workflow:**
  1. Enter `trans_key` (required, non-empty, validate `[A-Za-z0-9._-]+`).
  2. Render one input per active language (`km`, `en`, ...).
  3. Submit once: in one DB transaction, upsert each non-empty `(language_id, trans_key, trans_value)` (reject duplicate key on create with HTTP 409).
  4. Post-commit in `WEBC_DEV=1`: run `i18n_dev_export_if_enabled()`.
  5. Soft-delete on a key stamps `deleted_at` across all its language rows inside the same transaction.
- **Dynamic Pivoted Cells in `master_child`:**
  - Do **not** push dynamic languages into static `MD_Column.subcols[]`.
  - Add pivot metadata on `MD_MasterRow` (same pattern as `implode` lines in `src/layout/master_child.h`); load active languages once per request and pivot in C (dialect-neutral).
  - Two responsive templates under `display/component/`:
    - Matrix (`hidden md:table`) for desktop (`<= 4` languages).
    - KV Stack (`md:hidden grid grid-cols-[auto_1fr]`) for mobile and `> 4` languages.
  - Extend `md_append_col_search()` (`src/layout/master_child.c`) with `EXISTS` subquery against `translations.trans_value`.
  - Add `crud_contract_test.py` coverage if create/edit form shape changes.

## 10: Roles & Permissions Fully Controlled in DB `[NEXT]`

### Schema: Keep `system_configs` Intact, Add Normalized Route Tables
Add as a new migration (`migrations/0002_route_rbac.sql`):
- `app_routes`: `id`, `path_prefix` (UNIQUE), `match_kind` (`EXACT|PREFIX|ID_ACTION`), `access_level` (`PUBLIC|AUTH|ADMIN`), `require_mode` (`ANY|ALL`), `group_dict_id` (`NAV_GROUP`), `title_key`, `icon_svg`, `sort_order`, `is_enabled`, `is_locked`, `show_in_nav`, `dev_only`, timestamps, `deleted_at`.
- `route_permissions`: M:N join (`route_id`, `permission_id`, UNIQUE pair, timestamps, `deleted_at`) + indexes.
- Enforce `CHECK` values in C handlers too (MariaDB ignores some `CHECK` constraints).
- Seed route policies as a **Layer 2 `Seed_Spec`** (`SEED_ONCE | SEED_DEV | SEED_CLI`, reusing `seed_tsv_iter` + `seed_tsv_write_atomic`), never `WEBC_DEMO`.

### Move `pos.shop_name` to `translations`
1. Seed `shop.name` in `resource/i18n.tsv` for `km` and `en`.
2. Update `shop_name()` (`src/shop/shop.c`) and `report_shop_name()` (`src/report/report.c`) to call `tr("shop.name", "Delina Cafe")`.
3. Keep `legacy_name_for_query()` in `src/db/schema.c` untouched.
4. Remove `sd-cfg-shop-name` from baseline seeds after updating `test/pos_test.py`.

### Policy Engine & Single Source of Truth
C handlers stay statically registered in `src/http/route.c`. DB policy replaces 4 duplicated lists:
1. `auth_guarded_uri()` (`src/auth/auth.c`)
2. `perm_rules[]` (`src/auth/auth.c`)
3. `nav_items_add(...)` (`display/component/sidebar.h.tt`)
4. `tel_routes[]` (`src/layout/header.c`)

Required runtime invariants:
- Longest-prefix match on path boundary (`strlen DESC, path_prefix ASC`).
- Fail closed: load/DB error denies guarded routes; disabled or inactive `dev_only` returns `404`; `ADMIN` without active `route_permissions` denies (`403`) unless explicitly whitelisted.
- Self-lockout guard in C: locked routes (`is_locked = 1`) cannot be disabled, soft-deleted, or downgraded; reject removing `SD.USER.MGMT` from the last active role holding it; static assets bypass DB policy lookup.
- Fix `auth_resolve()` (`src/auth/auth.c`) first: remove `LIMIT 1` role cutoff (union all live `user_roles` -> `roles` -> `role_permissions` -> `permissions`) and replace fixed `char perms[640]` with dynamic `String_Builder`.
- In-memory `Route_Policy_Cache` invalidated post-commit on `/pos/routes`, `/pos/route_permissions`, `/pos/roles`, `/pos/permissions`, `/pos/role_permissions`, `/pos/user_roles` (note `sys.policy_version` for future multi-process setups).
- Cascade & audit: `app_routes -> route_permissions` in `md_cascades[]`; `pos_routes` / `pos_route_permissions` in `audit_tables[]` and `critical_table` in `audit_severity_for()`; route toggle endpoint `POST` only.

## 11: Documentation & Codebase Finalization `[NEXT]`
- Delete obsolete `test/test_endpoints.sh`.
- Remove `sql_lang_t` enum, `SQL_LANG_COUNT`, and `db->lang` once all code paths use `Sql_Driver` metadata and dynamic rewriting (collapse remaining `q[SQL_LANG_COUNT]` / `q[db->lang]` in `src/pos/*.c` and `src/shop/*.c`).
- Update `wiki/` documentation:
  - Multi-database architecture (`Db_Spec` store registry, Primary vs Geo DB, `DB_ACCESS_RO` guardrails).
  - Open driver registration API.
  - Generic `Seed_Spec` registry, modes/gates, `resource/i18n.tsv`, and `webc seed` CLI (`wiki/cli.md`, `wiki/database.md`).
  - `dictionaries` reference lookups and migration lifecycle.
- Run full verification:
  - `./build/bin/nob`
  - `SKIP_BUILD=1 ./test/run.sh`
  - `python3 test/audit_test.py --static-only --strict`

---

## Remaining Rollout Order
1. Finish Step 9b: wire `i18n_dev_export_if_enabled()` post-commit hooks, add grouped `trans_key` upsert + atomic multi-lang soft-delete, add pivoted matrix/KV-stack cell renderers in `master_child` + `EXISTS` search.
2. Start Step 10: fix `auth_resolve()` multi-role union + dynamic `perms` buffer (`src/auth/auth.c`).
3. Move `pos.shop_name` -> `shop.name` in `resource/i18n.tsv` (`shop_name()`, `report_shop_name()`, `test/pos_test.py`).
4. Add `migrations/0002_route_rbac.sql` (`app_routes`, `route_permissions`), baseline route policy `Seed_Spec`, `Route_Policy_Cache`, and wire `auth_gate()`, `perm_gate()`, `sidebar.h.tt`, and `tel_routes`.
5. Add `/pos/routes` master page + `route_permissions` child tab (`is_locked` guard, cascade, audit).
6. Update `test/pos_test.py` and `test/role_test.py`.
7. Execute Step 11 cleanup, wiki updates, and full verification suite.
```
