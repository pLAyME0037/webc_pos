Updated Implementation Plan reflecting completed work and upcoming tasks.

```
+ Completed: Phase 1 (Bug fixes, Postgres int binds)
+ Completed: Phase 2 (Sql_Fields, sql_exec, MD_Columns Option B across modules)
+ Completed: Phase 3 (Open driver registry, CRUD hooks, multi-file migrations)
+ Completed: Phase 4 (3-layer split: schema, baseline seeds, demo CLI)
+ Completed: Phase 5 (C-side invariants, drop triggers, C-side UUID inserts, audit cleanup)
+ Current / In Progress: Phase 6 (Portability audit, query token expansion, strict audit zero-HIGH)
- Next: Phase 7 (Geo DB isolation)
- Next: Phase 8 (Currencies & Languages consolidation into Dictionaries)
- Next: Phase 9 (Wiki documentation & final cleanup)
```

---

# Implementation Plan: WebC Refactor & Modernization

## Phase 1: Fix Broken Code & Postgres Integer Bind Bugs `[COMPLETED]`
- Fixed `src/core/webc_template.h` trailing space macro continuations and closed `if (!has_nonempty_)` block in `SERVE_UPDATE`.
- Fixed struct initializers in `src/pos/geo.c` (`prov_fields`) and `src/pos/permissions.c` (`prm_fields`).
- Fixed inline child columns in `src/pos/pos.c`.
- Fixed duplicate `case MDW_CHOICES:` / `case MDW_TEXTAREA:` in `display/component/master_child.h.tt`.
- Fixed `SQL_MYSQL` `sort_order` update in `src/pos/product_images.c`.
- Bound integers via `SQL_I(...)` in `sale.c`, `checkout.c`, `journal.c`.

## Phase 2: `Sql_Fields`, `sql_exec`, and `MD_Columns` (Option B) `[COMPLETED]`
- Defined `Sql_Fields` and `Sql_Field` in `src/db/sql.h`. Conversion via `sql_field_val()`.
- Implemented auto-bind statement executors: `sql_exec()`, `sql_exec0()`, `sql_exec_v()`, `sql_exec_fields()`, `sql_prepare_bind()`.
- Migrated child and master columns to `MD_Columns` (`MD_COLS_INIT`, `MD_COLS`).
- Converted 21 CRUD modules to `Sql_Fields` + `sql_exec`.

## Phase 3: Open Driver Registry & Extensible Migrations `[COMPLETED]`
- Implemented open `Sql_Driver` registry (`sql_register_driver()`, `sql_driver_by_name()`, `sql_driver_for_dsn()`, `db_open_driver()`).
- Added extensible DDL token expansion and non-SQL migration hooks (`drv->apply_migration`, `drv->expand_token`).
- Implemented structured CRUD vtable hooks (`db_crud_*`) with SQL fallback.
- Added in-place migration upgrade (`Migrations(name, sha256, applied_at)`). Dropped legacy `financial_ledgers`.

## Phase 4: 3-Layer Split (Schema / Baseline Seeds / Demo Seeder) `[COMPLETED]`
- Layer 1: Schema-only DDL (`migrations/0000_demo.sql`, `migrations/0001_schema.sql`). Zero table data.
- Layer 2: System baseline seeds (`src/db/seed_baseline.c`) executed inside bootstrap transaction.
- Layer 3: Demo & Geo seeder (`src/db/seed_demo.c`) gated by `WEBC_DEMO=1` or `webc seed`.

## Phase 5: C Invariants, C-Side UUIDs, & Driver Cleanup `[COMPLETED]`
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

## Phase 6: Portability, Security Audit & Static Fixes `[CURRENT]`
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

## Phase 7: Dedicated Geo Database Isolation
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

## Phase 8: Entity Consolidation (Currencies & Languages into Dictionaries)
- Consolidate single-purpose reference tables into polymorphic `dictionaries` table (`id`, `category`, `code`, `label`, `sort_order`, `metadata`, `created_at`, `updated_at`, `deleted_at`).
- Currency migration:
  - Seed currencies under `category = 'CURRENCY'`.
  - Store `symbol`, `minor_unit_scale`, `is_base` in `metadata` JSON or mapped columns.
  - Replace `currencies` table and FK references `@REF(currencies(code))` with `@REF(dictionaries(id))` or check constraint `CHECK (currency_code IN ('KHR', 'USD'))`.
  - Update baseline seed gate check to probe `dictionaries` instead of `currencies`.
- Language migration:
  - Seed languages under `category = 'LANGUAGE'`.
  - Use `code` for language identifier ("km", "en"), `label` for display name, `sort_order = 0` for default language, and `deleted_at IS NULL` for active status.
  - Repoint `translations.language_id` foreign key to `dictionaries(id)`.
  - Update `src/i18n/i18n.c` to read from `dictionaries` where `category = 'LANGUAGE'`.
  - Update `/pos/i18n` to manage `category = 'LANGUAGE'` records.
  - Drop standalone `languages` and `currencies` tables from `0001_schema.sql`.

## Phase 9: Documentation & Codebase Finalization
- Delete obsolete `test/test_endpoints.sh`.
- Remove `sql_lang_t` enum, `SQL_LANG_COUNT`, and `db->lang` once all code paths rely on `Sql_Driver` metadata and dynamic rewriting.
- Update `wiki/` documentation:
  - Multi-database architecture (Primary DB vs Geo DB).
  - Open driver registration API for SQL and NoSQL engines.
  - System reference lookup structure via `dictionaries`.
  - Seeding conventions and migration lifecycle.
- Run complete test verification:
  - `./build/bin/nob`
  - `SKIP_BUILD=1 ./test/run.sh`
  - `python3 test/audit_test.py --static-only --strict`
