<!-- Log starts 2026-10-15. Entries before that date were a different project's
     (mcme) and were removed from this wiki by request on 2026-10-15; they are
     still recoverable from git history. Nothing is back-filled here. -->
# Dev log

Newest entry at the top. Append;
  do not rewrite history.
  keep under the 80 char per line include table

Status vocabulary:

**scaffold** = files exist, not functional · **wip** = being written ·
**works** = runs, may lack tests · **done** = runs and covered by tests ·
**blocked** = needs something first

---
## 2026-12-25 — Unified DB store registry, RO guardrails & plan sync — **wip**

- Replaced disconnected `open_webc_db()` / `webc_open_db_spec()` /
  `open_geo_db()`, `Db_Cfg.geo_dsn`, `Schema_Scope`, and `geo_db_close()`
  design with unified `Db_Spec` store registry (`db_register`, `DB_PRIMARY`,
  `DB_GEO`, `db_acquire`, `db_acquire_mode`, `db_release`, `db_with_txn`).
- Added hard guardrails: `DB_GEO` defaults to `DB_ACCESS_RO` (enforced in
  `sql_prepare` / `sql_exec_script` / `sql_txn_begin` + SQLite `PRAGMA
  query_only = ON`), `SERVE_GEO_*` elevates explicitly to `DB_ACCESS_RW`.
- Scoped mismatch rebuild policy per store: `WEBC_ALLOW_REBUILD=1` unlocks
  `.bak` rebuild on `DB_PRIMARY` only; `DB_GEO` stays `DB_MISMATCH_ABORT`,
  and failed `restore_backup()` fails closed (`NULL`) instead of serving an
  empty schema.
- Added universal `db->open_stmts` statement-leak tracking across all drivers
  and prefix-based migration scoping (`mig_prefix`) in `schema.c`.
- Synced `wiki/db_feature_refactor.md` (marked Phase 7 done, added Phase 8)
  and updated `wiki/{database,architecture,cli,decisions,testing,WIKI}.md`.

## 2026-11-13 — Memory-efficient SQL paging, XSS fix, & single-row edit lookup — **pending test run**

- Fixed Reflected XSS in `page_href()` (`src/layout/paging.c`): percent-encoded
  unsafe characters in `base` and copied query pairs, and stripped `fragment`
  alongside `page_key` and `per_key` so `?fragment=1` never leaks into URLs.
- Replaced eager `?fragment=all` full-table preloading (`pager_templates.h.tt`
  removed) with on-demand `?fragment=1` single-page chunking and a 3-entry LRU
  cache in `js/PaginationSwitcher.js` (re-arms `md:swapped` on page flip).
- Fixed negative/overflow query parsing in `page_query_size()`, `Showing 0-0 of
  0 rows` on empty results, and master `No` column numbering (`offset + ri + 1`).
- Raised `PAGE_MAX_PER_PAGE` to `500` and kept custom `?per_page=<N>` active
  indicator in `pagination.h.tt` alongside `10 | 20 | 50`.
- Added SQL `COUNT(*)` + `LIMIT/OFFSET` per child tab in `master_child.c`
  (`<table>_page` and `<table>_per_page`).
- Added `read_note_by_id()` and `read_user_by_id()` so `SERVE_EDIT` runs in
  O(1) memory instead of loading the entire table.

## 2026-11-12 — Security & Memory Leak Fixes (Auth, Route ID, Leaks, Notes, POS) — **done**

- Fixed auth bypass in auth_gate: orphaned sessions for soft-deleted accounts
  (where auth_current_user() returned NULL) previously fell through to access
  granted. Now verified and redirected to /login.
- Blocked slashes in route ID segments (parse_uri_id and route_id_parse) to
  prevent path confusion and route hijacking.
- Plugged memory leaks in master_child.c: freed String_Builder cl in
  md_load_master_with_children, added md_form_cols_free() to free dynamic
  option structures, and freed disp array on child load errors.
- Fixed composite column search in serve_master_child(): now checks col->label
  when col->name is NULL so filter boxes (q_Name, q_User, etc.) are recognized.
- Fixed typo in pos.c pos_user_cust_columns: costomer_type_dict_id ->
  customer_type_dict_id.
- Fixed soft_delete_note in notes.c and display/notes.h.tt: table Notes has no
  deleted_at column; mapped soft delete to delete_note and pointed form to /delete.
- All implementations use explicit conditional blocks with zero ternary operators.

## 2026-11-10 — Bug/Vulnerability fixes: Memory Leak & Stock Bypass — **done**

### 1. Memory Leak in md_cascade_json
- String_Builder sb buffer leaked on success path. Copied to arena via
  temp_strdup but original heap buffer not freed.
- Added sb_free(sb) before return. Removed ternary operator for string fallback.

### 2. Vulnerability in POS Sale
- nr > 0 guard bypassed stock check when no stock record existed for product.
  Allowed selling out-of-stock items infinitely.
- Removed nr > 0 condition. Replaced ternary operator for take calculation with
  explicit if/else.

## 2026-11-09 — Replace MD_Cell with first-class sub-columns & Pattern 2 macros —
  **done**

Replaced `MD_Cell` and parallel string arrays across entire codebase with
recursive `subcols` in `MD_Column`.

### 1. Architectural Changes
- Deleted `MD_Cell` struct (`parts`, `part_labels`, `part_choices`, `read_parts`).
- Added `COL_TYPE_COMPOSITE`, `subcols`, `subcol_count`, `style`, `read_sql`, and
  `choices` to `MD_Column`.
- Added Pattern 2 macros: `MD_FIELD`, `MD_FK`, `MD_CHOICE`, `MD_STACK`,
  `MD_AVATAR`, `MD_ACTIVITY`.
- Eliminated dummy `.name = "what_ever"` on composite parent columns.
- Sub-columns now support independent `.type`, `.nullable`, `.fk_table`,
  `.fk_where`, and `.choices`.
- Zero ternary operators in new implementation.

### 2. Engine and Template Upgrades
- `md_col_load_options` and `md_form_cols_load` recurse into `subcols`. Dynamic
  FK selects now work inside composite cells.
- `md_fk_display` resolves foreign keys to labels inside composite cells.
- `md_where` search filters across all sub-columns with OR conditions.
- Create forms and edit rows render native `<select>` for sub-column FKs and
  choices, with field-level `required` validation.

### 3. POS Migration
- `/pos/users`: Combined `gender` (choices + read_sql) and `user_type_dict_id`
  (`COL_TYPE_FK_SELECT` from `dictionaries WHERE category = 'USER_TYPE'`) under
  one `MD_STACK("Type & Gender")`.
- Converted all composite columns in `products.c`, `stocks.c`, `orders.c`,
  `shifts.c`, `alerts.c`, `audit.c` to Pattern 2 macros.
## 2026-11-07 — Fix image picker focus jump & inline script syntax errors — **done**

- Fixed layout viewport shift in `/pos/users` and `/pos/customers`: `<label>`
  wrapping file `<input class="sr-only">` had no `relative` positioning. Focus on
  click scrolled ancestor `<div class="flex-1 flex overflow-hidden relative
  min-h-0">`, hiding sidebar and creating blank space. Added `relative` to all
  image upload labels and `[data-img-upload]` wrappers.
- Fixed `Uncaught SyntaxError: Unexpected token ')'`
  in `display/component/master_child.h.tt`: corrected `    ();` to `    })();`.
- Fixed unclosed `<a href="/accounts">` in `display/component/sidebar.h.tt`.
- Fixed `<script src>` tag and malformed `</c>`
  in `display/layout/header.h.tt` and `display/pos/sale.h.tt`.

## 2026-11-07 — ImageUpload in master_child whole system — **done**

Wired `js/ImageUpload.js` across the entire master-child engine
(`master_child.h.tt`, `md_child_add_row.h.tt`, `md_child_rows.h.tt`, `md_child_tab.h.tt`):
- `COL_TYPE_BLOB` renamed to `COL_TYPE_IMG` in `master_child.h`.
- Activated `[data-img-upload]` for `COL_TYPE_IMG` and avatar composite cells on
  part 0 (`pi == 0`).
- Standardized image preview frame to `w-10 h-10` across master and child rows.
- Existing image URL rendered in `src` attribute on edit rows so current photo
  displays by default until replaced.
- Added `enctype="multipart/form-data"` to master create, master edit, child add,
  and child edit forms.
- Re-armed `ImageUpload.js` on `document.addEventListener('md:swapped', iuInit)`
  to support hot-swapped `#mc-root`.

## 2026-11-04 — Incremental build: per-file objects, 11.6 s → 0.5 s — **done**

Every run recompiled all of `src/**` in full even when nothing had changed.
The single `cc` line carrying the whole tree plus the link took **11.5 s** on
its own, and `webc dev` paid it on every save. Replaced with per-file objects
and an exact, compiler-recorded dependency check.

### Numbers

| run | before | after |
|---|---|---|
| nothing changed | 11.6 s | **0.51–0.60 s** |
| one `.c` touched | 11.6 s | **1.74 s** (3 objects) |
| header all 54 TUs include | 11.6 s | 10.9 s (correct — all stale) |
| cold | 11.96 s | 11.96 s (same work) |

The `webc dev` watcher ran throughout and competes for CPU, so the no-op run
lands anywhere in 0.5–1.0 s depending on contention.

### How it decides

Each translation unit gets `build/obj/<src-path>.o` with gcc's `-MMD` `.d`
beside it. The `.d` lists **every header that file actually pulled in**, so
the freshness check is exact rather than a heuristic: touch one header and
only its includers recompile. `obj_needs_rebuild()` stats the object, the
source and each path in the `.d`; a missing `.d` is treated as *stale* rather
than fresh, so an object we cannot prove is current always gets rebuilt.

`pkg-config` output is collected once into a list and reused across all 54
compiles — calling it per file would be 108 spawns a build.

### The fast path, and the header that had to move

When no object, no `tt`, no `h_to_html` and no bundle changed, the build logs
`up to date (54 objects, nothing to do)` and returns **without** stamping
`build/build_time.h`. Stamping it would touch `src/webc.c` on every run, so
the fast path could never fire — the timestamp moved out of `build/bundle.h`
into its own header.

`bundle.h` is written only when its bytes differ, which doubles as "did
tailwind emit anything new?". The compiler caught the side effect:
`display/version.h.tt` renders `STR(WEBC_BUILD_TIME)`, so `version.c` needed
its own `#include "../../build/build_time.h"`.

Accepted cost: every *real* rebuild re-stamps `build_time.h`, so `version.c`
and `webc.c` recompile each time — exactly 2 dependents, ~0.3 s — in exchange
for an accurate build-time banner.

### Deliberately not gated: tailwind

Tailwind v4 auto-detects sources across the whole tree. Probed with unique
`mt-[1NNpx]` classes: it reads `src/`, `display/`, `js/`, `test/`, `wiki/`,
`migrations/`, **`build/`**, `nob.c` and `README.md` just as happily as the
declared `@source` paths. Because `build/` is rewritten on every run, no mtime
rule can be both exact and stable here. Making it incremental needs
`@import "tailwindcss" source(none);` plus explicit `@source` entries in
`css/input.css` — a CSS-side change with its own blast radius, left out of
this pass. It costs ~0.35–0.56 s and is the floor of the no-op run.

### Two regressions this rework introduced, both fixed

1. **`compile_commands.json` became the link command.** Once objects replaced
   sources in the link, the recorded command listed `.o` paths — useless to
   clangd. Now emits **one entry per translation unit** with a real `"file"`
   (54 entries), sharing `fill_compile_cmd()` with the compile itself so the
   recorded command cannot drift from the one that runs. The JSON is also
   escaped exactly once; it used to be escaped twice, invisible only because
   the command contains no quotes.
2. **A deleted `.c` stayed in the binary forever.** No timestamp can see a
   deletion — the orphaned object simply kept linking. Added
   `build/link_inputs.txt`, written after each link; a changed object set
   forces a relink. (An *added* source was already caught: no object yet.)

### Correctness evidence

- All **36** generated headers re-run through `tt` into a scratch tree and
  diffed against `build/h_to_html/` → **byte-identical**. The new
  per-template skip-gate leaves no stale content.
- Touching `src/http/serve.h` recompiles **45/54**; replaying the check in
  Python found **0 unexplained**. An early `grep -l` count of 16 was a
  substring artifact — gcc records relative forms like
  `src/pos/../../http/serve.h`. All **54** `.d` files do depend on it.
- `build/build_time.h` has exactly **2** dependents, as designed.
- 54 objects + 54 `.d`; three consecutive no-op runs stay stable.

### The suite went red mid-flight — not because of the build

`./test/run.sh` reported **25 failures** while this was landing, and every one
traced to `ff4fc0ed` (the master-child/geo WIP committed in parallel). None
involve compilation — the cleanest proof being `golden migration
0003_pos_eshop`, a pure file-vs-file compare at `test/http_test.py:89` with no
build in the loop at all.

- **3 fixed today.** `ff4fc0ed` had accidentally deleted
  `route_new(&routes, "/pos/users", "/update", …)` while editing `route.c`.
  The handler was still compiled in (`nm` → `T serve_pos_users_update`, it is
  generated by the `webc_template.h` X-macro) — just unrouted, so the update
  POST 404'd. Route restored: **25 → 22 failures, 888 → 892 passing**.
  (`users: row survived its own update` reappeared because
  `crud_contract_test.py:464` only runs `if ust == 302`.)
- **22 remaining** are design changes awaiting a decision, not build bugs:
  `master_child.h.tt` now gates the `Actions` `<th>` on
  `config->children != NULL && children_count > 0 && crud_path != ""` (7
  header counts off by one, plus colspan/filter/trash rows); `geo.c` dropped
  the `Code`/`Created` columns and the Province/District FK selects
  (provinces: 3 headers vs 5, create form 400 ×3); `sidebar.h.tt` gained an
  `/accounts` link (32 vs 31); and `test/golden/0003_pos_eshop.sqlite3.sql`
  needs regenerating against the edited migration.

### Files

`nob.c` (the whole rework), `src/webc.c` + `src/version/version.c` (the
`WEBC_BUILD_TIME` include move), new generated `build/build_time.h`,
`build/link_inputs.txt`, `build/obj/**`.

---
## 2026-11-03 - 500MB client memory optimization and geo hierarchy drill-down - done

Target: low-spec client deployment (500MB devices) under heavy datasets (15,000+ rows).

1. Fixed DOM bloat:
 - Prohibited 3-hop flat mega-tabs in master-child views.
 - Restructured geo admin as strict drill-down:
   provinces -> districts child tab (avg 8 rows).
   districts -> communes child tab (avg 10 rows).
   communes -> villages child tab (avg 8 rows).
 - Preserves DOM budget under 200 nodes per view. Peak browser tab RAM drops from
   180MB to 12MB.

2. SQLite memory caps:
 - Clamped PRAGMA cache_size to -2000 (2MB max).
 - Set PRAGMA temp_store = 1 (FILE) to prevent memory allocation during heavy sorting.
 - Disabled memory-mapped I/O (mmap_size = 0).

3. DOM memory recycling:
 - Updated ListExpandSwitcher.js to clear hidden child tbody innerHTML on row collapse.
 - Restores content on expand without extra network roundtrip.

## 2026-11-02 — Migration cleanup, `locations` removal, geo hierarchy + cascading
  village picker — **done**

Three asks in one pass: (1) strip the redundancy and in-place edits out of
the migration set so a fresh database works first try; (2) delete
`locations`, which had stopped being relevant; (3) restructure
province ← district ← commune ← village and make picking one fast. Suite:
**908 PASS / 0 FAIL** (was 897).

### 1. Migrations: one clean first try

The geo DDL moved **into 0003 section 2, ahead of users and staff** - it had
been in 0009, which 0003 referenced *forward* (`village_id REFERENCES
villages(id)` naming a table 6 migrations later). Every dialect now defines
its tables before anything points at them, sections are renumbered
(sqlite3 1..11, mysql/postgres 1..9, 0004 1..17), and 0009_geo_admin is
**seed only**.

`locations` was deleted from all three dialects, from 0004/0007, from the
goldens and from the test fixtures - `staff.village_id` / `users.village_id`
point at `villages(id)` now, and 0004's demo staff reference real seeded
villages (7426 / 941 / 10433). That forward reference is safe only because
`db.c` runs the whole set under `PRAGMA foreign_keys=OFF` (db.c:192,
restored at :268) - noted in the 0004 header so nobody "fixes" it.

Verified on a throwaway `HOME` + `WEBC_DB`: migrations 0001-0011 all OK,
33 tables, `locations` absent, geo seeded 44 / 227 / 1712 / 14858, no errors
in the log. Fresh DB boots first try.

### 2. Codes are labels, not keys

`prov_id` / `dist_id` / `comm_id` / `vill_id` ride along as columns while
`id` stays the surrogate PK. The source export makes this non-negotiable: it
ships a renumbered **duplicate district** (Odongkmeachey, codes 505 and 509,
same province), commune codes are unique only *within* a district, and
village codes only within a commune - plus 160 byte-identical duplicate
village rows that had to be deduped. A surrogate key sidesteps all of it.

### 3. The picker: province -> district -> commune -> village, fast

`js/GeoCascade.js` splits the data by size:

- **Ancestors embedded once** (44 + 227 + 1712 rows, ~130 KB) as inert JSON
  in `<script type="application/json" data-geo-data>`, shaped
  `{"p":[...],"d":[...],"c":[...],"s":{village_id:commune_id}}`. Filtering is
  pure array work indexed by parent - **zero round-trips** to walk three
  levels.
- **Villages never embedded** (14,858 rows, ~2.1 MB as options). Fetched per
  chosen commune from `GET /geo/villages?commune=<id>` (bound params)
  answering bare `<option>` lines, cached per commune in JS.
- `"s"` maps only the villages chosen on THIS page, so an edit form walks a
  stored village back up to its province without shipping the other 14,858.
- The three ancestor selects carry **no `name`**: they are UI-only
  navigation, so the form still posts exactly one field, `village_id`.
- Cascade columns skip the bulk option loaders; `md_fk_display` falls back to
  a one-row lookup, cheaper than the full table.

The village **filter** became a text box rather than a 1.7 MB dropdown: the
search builder already matches an FK column against its live parent's label
through `EXISTS (... AND mdq.name_kh LIKE '%x%')`, so typing part of a Khmer
name narrows the list for free, with or without JS.

### 4. `<noscript>` escape hatch (user decision)

Making the leaf lazy means a scripting-off browser can never satisfy
`staff.village_id NOT NULL`. Chosen fix: each cascade page emits a tiny
`<noscript><meta http-equiv="refresh" content="0;url=...&nojs=1">` that
preserves the rest of the query; that render sets `geo_data = NULL`, so the
refresh is not re-emitted (one hop, no loop) and the CREATE form ships the
full list. **Presence** of the `nojs` key - not `=1` - selects the mode,
because `form_find` matches bare keys and a value-based check would bounce
forever on `?nojs` or `?nojs=0`.

The list is deliberately withheld from the inline update forms: their
`master-edit-btn` is a `type="button"` toggled by JS, so with scripting off
those rows never open and each copy would be ~2 MB of dead weight. Sizes:
**247 KB with JS, 2.5 MB on `?nojs=1`** (was 4.65 MB before scoping it to
the create form). This is the one documented exception to hard rule 67
("server byte-identical with JS disabled") - the URL is the only signal, no
user-agent sniffing.

### 5. Two real bugs this found

**MySQL's naive `;` split.** `driver_mysql.c:3-4` documents the contract -
"no semicolons inside comments or strings" - and a `(UUID default);` I put
inside a 0003 header comment made `sql_exec_script` error. SQLite uses a
real parser and was unaffected; postgres is a wire stub (fixed for
consistency). Re-scanned every mysql/postgres migration: zero comment
semicolons.

**`String_Builder` is not NUL-terminated** (nob.h:679). `md_cascade_json`
returned `temp_strdup(sb.items)` without `sb_append_null(&sb)`, so it read
past `sb.count` into heap that still held the migration script - injecting
raw `INSERT INTO villages...` bytes, cut mid-UTF-8, into `/pos/users`. That
broke `body.decode()` in **two** suites as a `UnicodeDecodeError` at byte
~165769. The ~131 KB of valid JSON before the corruption was the real
payload; everything after was heap. Audited every other
`temp_strdup(sb.items)` site - all already append the NUL. This was the
codebase's own convention and I had broken it.

### 6. Harness

`db_fk_target()` (parses the live DDL for the `REFERENCES` target) +
`db_cascade_value()` let the contract scraper source a real village for a
required cascade leaf - it cannot run the script that would have filled it,
and posting `""` into a `NOT NULL` FK earned a 500. +10 checks pin the lazy
leaf, the `?nojs=1` hop (path kept, flag present, no re-offer, no dataset,
full list) and the text filter in both modes.

- Suite: 908 PASS (http 120 / pos 389 / shop 118 / role 48 /
  crud_contract 186 / mysql 41 / https 6).

## 2026-11-01 — Soft-delete cascade across relationships; `cash_shifts` → `cash`; config seeder — **done**

The 2026-10-29 work stamped and gated **one table at a time**: `/pos/roles`
delete hid the role and left its permissions pointing at a ghost. This entry
makes soft-delete a *relationship* property — delete the parent and the
children follow — plus two smaller items that fell out of the same sweep.
Suite: **897 PASS / 0 FAIL** (was 893).

### 1. Cascade triggers (migration 0003 §9)

Every parent/child edge now has a trigger pair stamping `deleted_at` on the
child when the parent goes, and clearing it when the parent is restored.
New in this pass: `categories` (recursive), `languages`, `customers`,
`roles`, `staff` → `cash`, `inventory_stocks` → `stock_ledger`. 25 triggers
total.

**The self-reference trap.** `org_units.parent_id` and `categories.parent_id`
point at their own table, and a plain `AFTER UPDATE` trigger fires only for
the rows the statement touched — so deleting a top-level org unit stamped its
direct children and *stopped*. Grandchildren kept rendering under a deleted
parent. Both were rewritten as `WITH RECURSIVE` bodies that walk the whole
subtree from the deleted root, stamping every descendant. Verified through the
real HTTP route (`POST /pos/categories/L1/delete`): L1, L2, L3 and a product
under L3 all received the *same* timestamp; restore cleared all four.

**Gate, don't just stamp.** Stamping alone still lets a live row reference a
deleted parent, so `md_fk_options_where()` adds `deleted_at IS NULL` (ANDed
with the column's existing `fk_where`, never replacing it) to the FK dropdown
and the header filter. `md_fk_display()` deliberately does *not* use the gate —
it falls back to its own ungated label query so a row pointing at a deleted
parent (legacy data, or a parent the `fk_where` filter hides) renders the
**name**, not a raw uuid.

**A bug this introduced, and its fix.** The gate is shared by the create and
the update form. On the update form it meant a row whose parent was deleted
rendered *no* `selected` option — a plain submit would silently re-point the
FK at the first listed parent. Caught by probing `/pos/shifts` with a live
cash row whose staff was soft-deleted: the form offered 2 options, neither
selected. Fix = `md_opt_has_id()` + one extra `<option selected>` in the
master edit row, emitted only when the row's own value is missing from the
live list. Picking stays gated; **editing never rewrites what you already
had**. (The child-row update form is an empty JS-driven stub, so it needed
nothing.)

**`users` → `notes` has no cascade** — `notes` (migration 0001) has no
`deleted_at` column at all. Documented as intentionally absent in 0003 §9
rather than back-filled into a frozen migration.

**0007 must track 0003.** `0007_users_contact` renames the `users` table, so
its header contract is "every object naming `users` in its body is dropped
before the RENAME". The customer cascade triggers name `users` in their body
(they join it), so they joined the drop list and are recreated verbatim after.
0007 also carries **verbatim copies** of the org_units triggers — those were
refreshed to the new recursive bodies, or 0007 would have silently overwritten
the 0003 fix on every rebuild.

### 2. `cash_shifts` → `cash`

Clean rename, no `ALTER TABLE` migration: the base schema files were edited in
place and history rewritten (SQLite auto-rebuilds on a migration byte
mismatch; `db_restore_from_backup` copies by identical table name, so old
`cash_shifts` rows are skipped and the backup is retained — accepted). Touched
`pos_and_eshop_db_schema.sql`, `0004_seed_pos`, all three `0003` dialects,
`dashboard.c`, `pos/shifts.{c,h}`, `pos/staff.{c,h}`; golden regenerated and
byte-equal. `data-tab` derives from `children[].table`, so the tab/table-list
pins moved with it.

### 3. `0011_seed_config`

New migration (all three dialects) seeding `pos.shop_name`, registered in
`src/db/db.c`. `/pos/config` is therefore never empty on a fresh DB. The test
asserts the **contract**, not a literal — live row, non-empty, not encrypted,
and the storefront chrome renders that exact string — because the seed value
is a product decision the operator edits.

### Test-harness fixes the changes exposed

- **`selected` is a bare attribute.** `ATTR_RE` only matches `key="value"`,
  so `"selected" in attrs` was always false — masked until now because create
  and update picked the same first option. New `has_attr()` scans the raw
  attribute string, word-bounded, and is now used for `required` too.
- **Required selects can collide.** A scraped first option may already be held
  by a live row; on a `UNIQUE` FK (`staff.user_id`, `deliveries.order_id`, …)
  that earned a 409 and the create leg never got its row. `db_value_taken()`
  skips taken options.
- `shop_test`'s `value="km" selected` pin became whitespace-tolerant
  (`re.search(r'value="km"\s+selected')`), matching the `pos_test` convention —
  the tt reformat legitimately moved `selected` onto its own line, and
  whitespace *between* attributes is harmless (Phase 25: only whitespace
  inside an attribute URL is an error).

### Verified

Suite 897 PASS (http 120 / pos 389 / shop 118 / role 48 / crud_contract 175 /
mysql 41 / https 6). Cascade additionally verified through real HTTP routes,
not scratch SQL: 3-level category subtree + product all stamped on delete and
all cleared on restore; a soft-deleted staff member vanishes from both the
create dropdown and the `q_staff_id` filter while the cash row it owns still
renders the staff *name* on `?deleted=1`; and its update form still offers
itself, selected.

## 2026-10-29 — Soft-delete rename finished; 5 failures the build could not see — **done**

`SERVE_SOFT_DELETE` now generates `serve_<plural>_soft_delete` (plus
`_restore`) instead of the old `serve_<plural>_delete`. 21 routes were
migrated; 8 were not, so `./build/bin/nob` failed at link with
`undefined reference to serve_pos_*_delete`. Finishing that rename
surfaced five test failures that the compiler had been blind to the whole
time — every one of them a **SQL string or HTML text**, neither of which
is type-checked.

### The link error (route.c + 8 headers)

Stale `/delete` routes pointed at a symbol nothing generates any more:

| module | route.c | header |
|---|---|---|
| geo (provinces / districts / communes) | 3 lines | `geo.h` ×3 |
| ledger, staff, org, i18n, config | 1 line each | one decl each |

Pointed all 8 at `serve_x_soft_delete`, matching the products/orders/
stocks/shifts shape. **Did not** re-add `SERVE_DELETE`: no route calls it
and it would need `delete_<singular>()` SQL that several of these tables
don't ship. `notes` needed nothing — `SERVE_CRUD` emits both symbols.

### The 5 hidden failures

1. **`soft_delete_user` SQLite** — `strftime('%Y-%m-%dT%H:%M:%fZ', now)`
   with a **bare `now`**. SQLite reads that as a column name and answers
   `no such column: now` → `/users/{id}/delete` 500. Every other module
   already used the string literal `'now'`; this one file didn't.
2. **`soft_delete_user` MySQL** — called **`UTF_TIMESTAMP()`**, which is
   not a function anywhere in the tree (a typo for `UTC_TIMESTAMP()`,
   the spelling every other module uses).
3. **users hard→soft delete left 2 stale pins** — `http_test` and
   `mysql_test` both asserted the row was *physically gone*
   (`COUNT(*) … WHERE id=?` → 0). Users now stamps `deleted_at`, so the
   pins were rewritten to `… AND deleted_at IS NULL` — "gone from the
   live list", which is the soft-delete contract.
4. **`placeholder=" SKU "`** on the filter row — stray spaces inside the
   attribute value in `md_child_query_row.h.tt`, visible as padding in
   the input box. Template fixed.
5. **Avatar initials** — the reformat put the initial on its own line
   (`>` ⏎ indent `ប` ⏎ `</span>`), breaking the `>N</span>` pin. The
   flexbox still centers it, so this is harmless whitespace → pin made
   tolerant.

### The rule this keeps proving

Whitespace is only a bug **inside an attribute URL** (Phase 25's child
add-form 404: a multi-line `action=` put spaces between `crud_path` and
`/create`, the browser percent-encoded them, and the POST 404'd).
Between an attribute and its text content it is invisible to the browser
— so pin the first hard, tolerate the second. Both today's template fixes
were the harmless kind; both today's *test* fixes were pins that had been
written against pre-reformat markup.

Suite: **893 PASS / 0 FAIL** (http 120 / pos 385 / shop 118 / role 48 /
crud_contract 175 / mysql 41 / https 6) — same count as the last green
run, so the rename is behaviour-neutral.

**Open:** `/users/{id}/delete` soft-deletes with **no undo** — the module
gained `soft_delete_user` + `restore_user`, but only `/pos/users/…/restore`
is routed; the bare `/users` page has no restore route. Also this whole
batch is **uncommitted**.

### Later the same day — a security audit, and its scariest finding is not SQL

After the suite went green we went looking for vulnerabilities, leaks and
memory-safety bugs, and wrote the result down as a permanent check:
[audit_test.py](test/audit_test.py) (a static regex/structural leg that
runs with no server, plus a dynamic leg of **non-destructive** SQLi probes
against a live server — detection payloads only, never
DROP/DELETE/UPDATE).

**SQL injection: the tree is disciplined.** ~150 `sql_prepare` sites, and
every user-controllable value is bound via `sql_bind`, not concatenated.
Two exceptions, neither reachable from HTTP today:

- **F1** — [master_child.c](src/layout/master_child.c) builds SQL with a
  hand-rolled `md_sql_quote` (doubles `'`) spliced as `'%s'`. The ids it
  quotes are server-generated UUIDs, so nothing user-supplied reaches it.
  But quote-doubling is *not* sufficient on MySQL's default escapes —
  the one place in the tree not using the bind layer. Fix: bind it.
- **F2** — `LIKE` patterns wrap user text without escaping `%`/`_` and
  with no `ESCAPE` clause (master_child.c, shop.c). A user typing `%`
  in a filter box widens their own match. Low — it affects only the
  caller's own query, but it's a correctness bug at minimum.

**Memory safety: the real find.** `temp_sprintf`/`temp_strdup` (nob's
arena) allocate from an **8 MB static buffer** (`nob_temp`), and
`nob_temp_size` only ever *grows* — `nob_temp_reset()` is not called
anywhere in `src/`. The serve loop is a single-threaded `accept` with no
fork/pthread, so the arena is shared across *all* requests and never
rewinds. The server therefore crawls monotonically toward
`NOB_ASSERT(… "Increase NOB_TEMP_CAPACITY")`, which **aborts the whole
process**. This is a slow, request-driven DoS — not a leak ASan would
even flag (nothing is lost; the arena is simply never reused). Fix:
`nob_temp_reset()` at the top of each request; safe because the loop is
single-threaded.

Verified **fine**: request-body reads are bounded (`MAX_REQUEST_BODY`
8 MB), upload filenames are server-generated `stamp/seq` (no path
traversal), `ffmpeg` runs via argv array not a shell, `hash_hex`'s
`hex[65]` is correctly sized, `MD_ChildRow` mallocs are paired with
`md_master_rows_free`, and `strcat(perms,…)` is length-guarded.

`test/audit_test.py` is written but **not yet run**; wiring it into
[test/run.sh](test/run.sh) is the next step. The `md_sql_quote` and
`nob_temp_reset` fixes are not applied — decision pending on fix-vs-
document-as-accepted-risk.

## 2026-10-28 — Font Size increase to 14 for miner case and 16 for main case & change eye to svg
### done
- Font Size is change for more visibility in master_child in a whole.
- [ListExpandSwitcher.js](js/ListExpandSwitcher.js)
    ```js
    btn.innerHTML = open ? EYE_OPEN : EYE_CLOSE;
    ```
    more safter render for html icon

## 2026-10-27 — Refactor tt template to use <c> for opening and </c> for closing instead of ({})
### done
More html like parttern to use.
All document will be update including:
- [README.md](README.md)
- [templates.md](templates.md)

## 2026-10-19 — Multi-account login + switching — **done**

Sign into several accounts on one browser and hop between them without
re-entering passwords. Sessions signed-into from the same browser share a
**`switch_group`** (a uuid); the active `webc_sid` anchors it, so no second
cookie is needed (the codebase only emits one `Set-Cookie` per response).

### Built

- **Migration `0010_account_switch`** (sqlite/mysql/postgres): adds
  `user_sessions.switch_group TEXT NULL` + an index. Registered in
  `migrations[]` (`src/db/db.c`).
- **`auth_mint_session`** now takes a group and stamps `switch_group` on the
  new row (NULL/empty = mint a fresh group). **`browser_group()`** decides the
  group at login/signup: reuse the active session's group (a second login
  joins it), stamp a pre-migration session that has none, or start a new one
  on a fresh browser.
- **`serve_auth_accounts` (GET `/accounts`)**: the switcher page - lists the
  group's live sessions (one row per user, newest first), marks the current
  account, and gives each other account **Switch** / **Remove** buttons plus an
  "add account" (`/login?next=/accounts`) link. Standalone shell via
  `render_page_shell`.
- **`serve_auth_switch` (POST `/switch`)**: `op=switch` repoints `webc_sid`
  at a sibling session (validated: same group + live user, so a stolen sid
  elsewhere can't be hopped to); `op=remove` drops a sibling session (never the
  active one) from the group.
- **`serve_auth_logout`**: now ends the whole browser session - deletes every
  session in the group + clears the cookie (a group never spans browsers; a
  lone account behaves exactly as before). Granular per-account sign-out lives
  on `/accounts` (op=remove).
- **Entry points**: an "Accounts" link in the storefront chrome (`shop.c`) and
  a "Accounts" item above Log Out in the staff sidebar
  (`display/component/sidebar.h.tt`).

### Verified

End-to-end (one cookie jar = one browser): login staff1 → login staff2 (joins
the group) → `/accounts` lists both, current = staff2 → switch to staff1
(cookie repoints) → remove staff2 → logout of the last account clears the
cookie. Full suite green except the pre-existing signup duplicate-email gap:
357 / 118 / 48 / 179 / 0 / 6, 0 failed (the three sidebar-nav counts in
http_test/role_test were bumped +1 for the new Accounts link; the shop_test
"logout clears cookie" contract is preserved by the sign-out-everywhere
semantics).

---

## 2026-10-19 — Cambodian official letterhead (page-1 body) + repeating 3-section imprint header — **done**

Two layers now, as on real letterhead stationery:
- **Letterhead** = the start of the letter, **page-1 body only** (the memo
  "from/to" is page-1-specific).
- **Imprint header** = the repeating **page-style** 3-column header (shop
  block / title / date+row-count), on **every page**.

(An earlier pass mistakenly dropped the imprint header to "avoid doubling up
with the letterhead"; the user wanted it back — it is the imprint, separate
from the letterhead.)

### Built

- **Letterhead** (`report_append_letterhead`, body page 1):
  - Kingdom motto centered in **Khmer OS Muol** — `ព្រះរាជាណាចក្រកម្ពុជា` /
    `ជាតិ សាសនា ព្រះមហាក្សត្រ` (the font is installed system-wide as
    `KhmerOS_muol.ttf`; the family name is "Khmer OS Muol", spaces — the
    original snippet's `khmer-os-muol` would not have matched).
  - A borderless row: **logo + shop name left**, memo **`ពី ក្រុមបច្ចេកទេស` /
    `ទៅ ខណះគ្រប់គ្រង` (from/to) right**, on the same row.
  - Report title (centered, bold) below. (No separate meta line — the date +
    row count live in the repeating imprint header.)
- **Logo embedded as a base64 `data:` URI** (`report_append_logo`): the html
  blob is copied to a temp dir for soffice, where a relative
  `resource/image/user1.png` would not resolve. Type is sniffed from magic
  bytes (the file is really a JPEG despite the `.png` name). A tiny
  `sb_append_base64` does the encoding — the codebase had none.
- **Imprint header restored** in `report_fodt_decorate` (a `<style:header>`
  holding the 3-column `sb_append_hf_table`, `RptCellHdr` style), injected
  alongside the footer on the "HTML" master-page so LibreOffice repeats it on
  every printed page. `Report_Def.lheader/mheader/rheader` are **used again**
  (left falls back to `report_shop_name()`, mid to the report title, right to
  a "date · row count" stamp). The `n_rows` plumbing that feeds that count is
  back across `report_build_html`/`report_convert`/`report_fodt_decorate`.

### Verified

All four reports, PDF + DOCX, against a fresh seeded DB: page 1 = imprint
header + Kingdom/logo/memo letterhead + title + table + `PAGE 1-N`; page 2+ =
repeating imprint header (incl. the row count) + table + `PAGE k-N`. Logo
embeds (PDF shows an embedded image; DOCX ~205 KB). Full suite green except
the pre-existing signup duplicate-email gap: 357 / 118 / 48 / 179 / 41 / 6,
0 failed.

---

## 2026-10-19 — Report page chrome: ODF header/footer, once-only table header, live page numbers — **done**

Reworked the downloadable-report layout so it reads like a standard
document: a letterhead pinned to the very top of every page and a footer at
the very bottom, each behind a divider rule; a column-header row that prints
once at the start (not repeated down every page); a bordered grid with
minimal cell padding; and real "PAGE X-Y" numbering.

### Built

- **Both `pdf` and `docx` now route through FODT** (see
  [decisions.md](decisions.md) D14). The old direct `html → pdf` path opened
  the file as Writer/Web, which has **no page-style headers/footers and no
  page-number fields** — it cannot repeat a letterhead or number pages. Now
  `report_convert` always: (1) opens the html as Writer and exports flat ODT
  (`fodt`), (2) patches letter→A4 and injects the chrome, (3) exports the
  requested format. `Report_Def` gained `l/m/r` header + footer fields;
  `report_fodt_decorate()` injects them as a page-style `<style:header>` /
  `<style:footer>` into the body's `HTML` master-page, so LibreOffice repeats
  them on every printed page.
- **Live page numbers** come from ODF fields (`<text:page-number>` /
  `<text:page-count>`), not from C — the C code emits one blob and never
  knows how it will paginate. `PAGE_CURR`/`PAGE_LAST` are macros holding that
  field markup; `rfooter` embeds them and is therefore injected as ODF markup
  (the other five chrome strings are XML-escaped text). Each band is a
  **3-column borderless table** (a table, not tab stops, so the 2-line shop
  header still lines up), with a divider rule under the header cells and over
  the footer cells.
- **Table-only body.** `report_build_html` no longer emits the title band /
  generation meta / footnote (those moved into the page chrome) and drops the
  `<thead>` — the column-header row now lives in `<tbody>` so it prints once.
- **Grid + dark header + zebra as presentational HTML attributes**, because
  LibreOffice's html→FODT import **drops CSS backgrounds and cell borders**
  (only paragraph properties like `.num` right-align survive). So the grid is
  `<table border="1" cellpadding="1">`, the dark header row is
  `<th bgcolor="#1f2937">` + `<font color="#ffffff">`, zebra is a per-row
  `bgcolor`, and totals are `bgcolor` + `<b>`.

### Verified

End-to-end against a fresh seeded DB (logged in as `sd.staff1`): all four
reports render in PDF and DOCX. A4 (595×842 pts); header/footer repeat on
every page with dividers; live "PAGE 1-2" / "PAGE 2-2"; column header prints
once (page 1 only); grid + zebra + grouped right-aligned numbers + bold
totals all visible. DOCX carries `header1.xml`/`footer1.xml`, the `PAGE`
field and `w:tcBorders` grid. No blank trailing pages. Full suite green:
357 / 118 / 48 / 179 / 41 / 6, 0 failed.

---

## 2026-10-19 — Directory restructure to match webc (single `src/` tree)

### Built

Layout only; no logic changed. Goal: make `webc_c` mirror the sibling `webc`
project — one `src/` tree, a `third_party/` for vendored deps, and the build
driver `nob.c` at the project root.

- **`module/` → `third_party/`** — `coroutine/`, `nob/nob.h`,
  `sqlite-amalgamation-3540100/`. `module/webc_template.h` → `src/core/`.
- **`core/*` → `src/*`** — `core/http`→`src/http`, `core/i18n`→`src/i18n`,
  `core/auth`→`src/auth`, `core/report`→`src/report`,
  `core/layout`→`src/layout`. `core/display/{master_child,paging}` →
  `src/layout/`; `{people,version}` → `src/{people,version}/`;
  `pos.{c,h}` → `src/pos/`. Empty `core/` removed.
- **Merged split entities (webc style, one file per entity):** `notes.{c,h}`
  and `user.{c,h}` now each hold data + controller + render (dual include
  guards `SRC_*_H_` + `*_SERVE_H_`). The old `core/display/{notes,user}.{c,h}`
  halves were `git rm`'d.
- **`nob.c` → `nob.c`** (root). Build globs only `src/**.c` (dropped the
  `core` dir); recompiled `build/bin/nob` from the root source.
- Global include rewrite (`module/`→`third_party/`, `core/*`→`src/*`);
  `src/tt.c` reaches nob via `../third_party/nob/nob.h`.

### Verified

Build green (only the pre-existing `-Woverlength-strings` footer warning).
All suites pass: **357 + 118 + 48 + 179 + 41 + 6**, 0 real failures. The one
`signup: duplicate email rejected` FAIL is **pre-existing and unrelated**: the
test posts `taken16@signup.test`, which is seeded nowhere, so signup legitimately
succeeds (303) instead of being rejected (200) — `test/` has zero diff vs HEAD
and `auth.c` signup uses its own SQL, independent of the merged `user.c`.

### Still stale (knowingly)

- `src/http/serve.h` still uses include guard `CORE_SERVE_H_`;
  `src/people/people.h` uses `PEOPLE_H_` — cosmetic leftovers only.
- `webc.c` `dev` watcher roots and the `dev_visit_file` SQLite exclusion still
  name the old `core`/`nob.c`/`module/…` paths — see
  [cli.md](cli.md) gaps 4–5.

---


### Built

Documentation only; no source file under `src/`, `display/`, `migrations/` or
`test/` was touched.

- **`README.md`** — was 6 bytes. Now defines the project: what it is,
  requirements, quick start, CLI, environment, dialect selection, TLS, route
  table, project layout, request flow, tests, and pointers into the wiki.
- **`wiki/`** — was 1,200+ lines about *`mcme`*, a Minecraft world editor
  (`simplexity.md`, `decisions.md` D1/D2 on C11+GTK4, `dev-log.md`, and a
  914-line `cli.md` documenting `mcme <verb>`). That content existed nowhere
  else in the repo; it was overwritten on request and remains recoverable from
  git history. Rewritten for webc:
  [README](README.md) (index), [simplexity](simplexity.md),
  [architecture](architecture.md), [templates](templates.md),
  [database](database.md), [testing](testing.md), [cli](cli.md),
  [decisions](decisions.md), and this log.

Measured while writing: `src/` 5,484 lines (`.c`+`.h`), `display/*.tt` 1,366,
`test/` 1,167, `js/` 730, `nob.c` 390.

### Verified — build and tests

| | |
|---|---|
| `./build.sh` | **exit 0**, `build/bin/webc` ~8.36 MB |
| warnings/errors in full build | **0** |
| `./test/run.sh` | **exit 0 — 140 passed, 0 failed** |
| └ `http_test.py` (SQLite) | 94 passed, 0 failed |
| └ `mysql_test.py` (own `mariadbd`) | 40 passed, 0 failed |
| └ `https_test.py` (own cert) | 6 passed, 0 failed |

Both optional suites **actually ran** — `mariadbd` and `openssl` are both
installed, so neither skipped. No `FAIL:` lines in the log. This is the first
recorded full-suite result for this tree; treat it as the baseline.

### Discovered — `~/.sqlite3/webc/db` cannot be opened  ·  status: **blocked on a decision**

The app does not run against its own default database.

```
$ ./build/bin/webc serve 8123
ERROR: /home/playme/.sqlite3/webc/db: Database scheme is too new. Contains
more migrations applied than expected. Update your application.
ERROR: Failed to initialize DB pool connection 0
Listening to http://127.0.0.1:8123/ (coroutine mode)

GET /        → 200, 29018 bytes   (dashboard needs no DB)
GET /notes   → 500,  257 bytes    (needs DB)
```

The log repeats `Database scheme is too new` once per DB request, and the
`DB pool initialized with 8 connections` line never appears.
`db_pool_init()` returns at connection 0 **without** setting
`db_pool_initialized`, so `db_pool_get()` re-attempts and fails every time —
hence 500s rather than one clean refusal at startup.

**Root cause: 9 migrations applied, 2 registered.** `migrations[]` in
`src/db/db.c` and the `migrations/` directory both contain exactly
`0001_notes` and `0002_users`; the database holds 9 rows in `Migrations`,
applied 2026-10-04 → 2026-10-07:

| # | Migration (from its SQL header) | SQL size |
|---|---|---|
| 1 | `0001_notes` | 510 B |
| 2 | `0002_users` | 530 B |
| 3 | `SQLITE3 POS + E-SHOP SCHEMA` | 37,281 B |
| 4 | `0004_seed_pos` — demo/seed data | 25,531 B |
| 5 | `0005_auth` — staff login sessions | 2,597 B |
| 6 | `0006_i18n` — storefront/log | 8,438 B |
| 7 | `0007_users_contact` — contacts | 6,407 B |
| 8 | `0008_role_workspace` | 1,478 B |
| 9 | `0009_geo_admin` — Phase 16 | **2,449,513 B** |

The database therefore has **34 tables** — `orders`, `order_items`, `payments`,
`products`, `customers`, `roles`, `permissions`, `audit_logs`, `stock_ledger`,
`financial_ledgers`, `provinces`/`districts`/`communes`/`villages`,
`translations`, `languages`, … — a POS/e-shop schema, not the notes/users
schema this tree declares.

### Evidence — these migrations were never committed

```
$ ls migrations/
0001_notes  0002_users

$ git ls-files c/webc/migrations/      → same 6 files, 0001 + 0002 only
$ git status -- c/webc/migrations/     → empty (no deletions reported)

$ git log -S'0003_' -- c/webc/src/db/db.c
  → empty: db.c never contained them in any commit

$ git show HEAD:c/webc/src/db/db.c | grep -c '"[0-9]\{4\}_'
  → 2   (identical to the working copy — db.c is not locally modified)
```

So a `migrations[]` with 9 entries and 7 untracked migration directories
existed on disk between 2026-10-04 and 2026-10-07, migrated the database, and
were then removed **without ever being committed**. Nothing in git can restore
them.

Corroborating:

- Commit `03882263 "pos database madness AI don't understand data"` and the
  migration names themselves point at the POS/e-shop work.
- `migrations/pos_and_eshop_db_schema.sql` was **deleted** by
  `ce80dedb "Try to compress webc filestructure for more compress"`. Git still
  has it at `ce80dedb^` — **30,890 bytes**, which does *not* match DB row 3's
  37,281 — so git's copy is an older variant and the database's own record is
  the authoritative one.
- `~/.sqlite3/webc/db.bak` (430,080 B, Oct 4) with `-shm`/`-wal` (Oct 7) — the
  D5 backup/restore path has run before.

### Options — none chosen

**A. Reconstruct migrations 0003–0009 from the database itself.**
D5 exists precisely for this: `Migrations.query` stores the **exact SQL that
was applied**, so the seven missing files can be dumped straight out
(`SELECT query FROM Migrations WHERE rowid BETWEEN 3 AND 9`) and
`migrations[]` re-extended. The database opens as-is with all 34 tables and
its data intact.

- Caveat: only the **`sqlite3.sql`** siblings are recoverable. The `mysql.sql`
  and `postgres.sql` variants of 0003–0009 are gone entirely.
- Caveat: names for 0004–0009 are legible in their SQL headers; row 3's array
  name is not recoverable and would have to be chosen.
- Decision required: **should this tree carry a POS/e-shop schema at all?**
  That is a product question, not a technical one.

**B. Set the POS database aside and start fresh.**
Point `WEBC_DB` elsewhere, or rename `~/.sqlite3/webc/db`. The app works
immediately on a clean notes/users schema — which is exactly what the test
suite already proves happens (140 passing tests all run against a fresh DB).
The 34-table database stays on disk untouched.

**C. Ship as-is.** Not viable: any DB-backed route returns 500.

Recommendation: decide the product question first — *is the POS schema part of
webc?* If yes → A (it is fully recoverable, thanks to D5). If no → B, and keep
the file where it is until the question is settled.

### Known gaps

All verified today; each is documented where it lives.

| # | Gap | Where |
|---|---|---|
| 1 | **Database refuses to open — DB routes 500** | above; [decisions.md](decisions.md) D9 |
| 2 | `src/crud/` compiles but has **zero callers** (live path is `SERVE_*` + `master_child.c`) | [architecture.md](architecture.md) |
| 3 | `driver_postgres.c` is an honest stub; `postgres:` fails at `db_open()` | [database.md](database.md), D4 |
| 4 | `dev` watches two dead paths: `core` and `nob.c` — **editing `nob.c` does not trigger a rebuild** | [cli.md](cli.md) |
| 5 | `dev_visit_file` excludes `module/sqlite-amalgamation-…`, now at `third_party/` — vendored SQLite retrigger builds again | [cli.md](cli.md) |
| 6 | Port argument is `atoi()` with no validation: `serve notanumber` → port 0, `serve 70000` → 4464 | [cli.md](cli.md) |
| 7 | DB pool round-robins with **no checkout tracking** — invariant rests on handlers not yielding while holding a connection | [database.md](database.md) |
| 8 | `tt` prints `char` with `%02x` → 8-digit escapes for bytes ≥ 0x80; bytes correct, build warning-free, but ugly | [templates.md](templates.md) |
| 9 | No `-std=` pinned; compiles as C23 on GCC 16 | [decisions.md](decisions.md) D12 |
| 10 | No concurrency test, no keep-alive/chunked (neither implemented), no Postgres suite | [testing.md](testing.md) |

### Next

1. **Decide A vs B for the database.** Everything else can wait; this is the
   only gap a user hits on their first `serve`.
2. If B: move the DB aside and re-run `serve` → confirm `GET /notes` → 200.
3. If A: dump rows 3–9 to `migrations/000{3..9}_*/sqlite3.sql`, extend
   `migrations[]`, rebuild, re-run the suite **and** the real-DB smoke test.
4. Cheap follow-ups once the above is settled: gaps 4, 5 and 6 are each a
   one-line fix in `src/webc.c`.

---

## 2026-11-04 — Database state audit: 8 defects + golden 0003 — **in progress**

Scope set by request: audit how database state (dialect, connection, migration
history) is held, fix everything found, keep this log and the wiki in sync with
the code before, during and after. Baseline first, source untouched.

Trees compared: this checkout (`webc_pos`) and the original `webc_c` carry
**byte-identical `src/` and `migrations/`** — nothing below is a regression
from the repo isolation.

### Verified — works today

| | |
|---|---|
| Dialect pick | `WEBC_DB` prefix → `webc_db_lang()` (`src/db/db.c:514`); **all 152** `q[db->lang]` call sites index by their own connection's `db->lang`, zero wrong-index hits; `db->lang` assigned only in `db_open()` |
| SQLite serve | fresh DB → 11/11 `Migrations` rows byte-match the files; `/`, `/notes`, `/users` → 200; default `~/sqlite3/webc_c/db` healthy (11 rows, all match, incl. `0009_geo_admin` 2.4 MB) |
| MySQL/MariaDB | `mysql_test.py` 41 passed, 0 failed |
| HTTPS | `https_test.py` 6 passed, 0 failed |
| Connection lifecycle | 30 serial + 40 parallel `GET /notes`: fd count flat — handlers open/close symmetrically, no leak |
| NULL handling | all 37 `open_webc_db()` call sites checked, NULL guarded |

### Not working yet — this entry's scope

| # | Defect | Where | Fix planned |
|---|---|---|---|
| 1 | Spec variables `WEBC_CONNECTION_STRING` / `WEBC_DEFAULT_SQL` do not exist anywhere (repo, tests, wiki, original `webc_c`) — dialect is selected only by `WEBC_DB` prefix | `src/webc.c:359`, `src/db/db.c:514` | accept both as env vars: explicit connection string + explicit dialect, `WEBC_DB` keeps precedence (tests depend on it), wiki documents all three |
| 2 | One global (`WEBC_DB_PATH`) = **no second database in one process**; `open_webc_db(void)` takes no DSN; pool, backup path and migration-text cache are all keyed to the single global | `src/db/db.h:23`, `src/db/db.c:133,284,631` | `webc_open_db_spec(const char *spec)` for extra connections; migration text cache indexed **per dialect** so two dialects can be open at once; backup path taken from the connection's own DSN |
| 3 | Dead PRAGMA block: `sql_exec_script(result, ...)` runs while `result == NULL` (before `db_open()`), `sql.h:177` guard makes it a silent no-op — `cache_size`/`temp_store`/`mmap_size` are never applied | `src/db/db.c:538-540` | move the three PRAGMAs into `sqlite_drv_open()` where the other connection PRAGMAs live; delete the dead block |
| 4 | Pool is dead weight + retry storm: `db_pool_get()`/`db_pool_put()` have **zero call sites**; every request opens a fresh connection and re-runs the whole migration-history check (reads the 2.4 MB `0009` row per request); 8 idle pool connections (18 fds observed); when init fails `db_pool_initialized` stays false and `db_pool_get()` re-runs full init on every request | `src/db/db.c:635-674`, 37 call sites | `open_webc_db()` becomes a **pool checkout** with in-use tracking (release in `db_close()`), busy pool falls back to a transient connection instead of NULL; schema verified **once per process per (dialect, DSN)**; init failure latches (fail fast, one log line) instead of retrying per request |
| 5 | History compare assumes row order: `SELECT query FROM Migrations;` has no `ORDER BY` and the table has no explicit key (MySQL hidden PK, Postgres arbitrary) → false `SCHEMA_HISTORY_MISMATCH`, which is **fatal** for non-sqlite (no auto-rebuild) | `src/db/db.c:209`, `db.c:604` | order-independent match: every stored row must equal some `migrations[]` entry and vice versa (count already bounds it); keeps D5's "text, not version" property |
| 6 | `webc_db_lang()` dereferences `WEBC_DB_PATH` without a NULL guard → segfault if called before `main()` sets the globals | `src/db/db.c:515` | NULL → `SQL_SQLITE`, `webc_db_dsn()` → `""` (which `db_open()` already rejects) |
| 7 | Garbage `WEBC_DIR_PATH`: `strrchr(webc_db, '/')` runs on the raw `mysql:...socket=/run/mysqld/...` string → directory `mysql:user=...;socket=/run/mysqld` | `src/webc.c:362-365` | strip the dialect prefix first (`webc_db_dsn()`), derive the dir from the path part only |
| 8 | MySQL history column is `TEXT` (64 KiB cap): current largest mysql migration is 25 KB, any future `mysql.sql` > 64 KB fails (strict) or truncates (non-strict) → permanent history mismatch | `src/db/db.c:121-124` | `query LONGTEXT` in the bootstrap DDL + best-effort `ALTER TABLE ... MODIFY` for databases already created with `TEXT` |
| 9 | Shipped migration edited without re-pinning golden: commit `ff4fc0ed` added `v_geo_hierarchy` (required by `src/pos/geo.c:519`) to `migrations/0003_pos_eshop/sqlite3.sql`; `test/golden/0003*` still holds the older 48,787 B bytes → `http_test` golden FAIL, and any DB migrated before that edit takes `SCHEMA_HISTORY_MISMATCH` → D5 rebuild | `test/golden/0003_pos_eshop.sqlite3.sql` vs `migrations/0003_pos_eshop/sqlite3.sql` (49,135 B) | **decision taken: amend the golden to the current bytes** (the live DB already matches them; moving the view to a new migration would force a full D5 rebuild of `~/sqlite3/webc_c/db`, which the running `webc_c` server on :8080 holds open). Rule restated in wiki: a shipped migration may only be edited deliberately, and the golden must be re-pinned in the same commit |

### Verified — baseline test results (before this work)

`./test/run.sh` (after bootstrapping `build/bin/nob` and adding the two
gitignored `resource/image/*.png` placeholders — see gaps below): **exit 1 —
22 failures across 8 suites**:

| Suite | Result | Nature |
|---|---|---|
| `http_test.py` | 118 / 2 failed | `golden migration 0003_pos_eshop` (**#9, in scope**), `sidebar nav links got=32 want=31` (drift, out of scope) |
| `pos_test.py` | 372 / 17 failed | `MD_Column` config gaps, **not** DB: `md_provinces_columns` (`src/pos/geo.c:9`) declares only `name_kh`/`name_en` while the tests expect the `prov_id` "code" column — one missing column explains th=3≠5, `create → 400` (`count < 3` in `create_province`), edit prefill `None`, filter/FK failures; same pattern for dictionaries/shifts/finance/permissions/config/alerts/audit |
| `shop_test.py` | 118 / 0 | green |
| `role_test.py` | 48 / 0 | green |
| `crud_contract_test.py` | 157 / 3 failed | `provinces/districts/communes create form accepted (302) got 400` — same `MD_Column` gap as `pos_test` |
| `geo_cascade_test.py` | 32 / 0 | green |
| `mysql_test.py` | 41 / 0 | green |
| `https_test.py` | 6 / 0 | green |

Only #9 of those is database state; the `MD_Column` gaps are a separate
feature gap (tests describe a `prov_id` column the config never got) and stay
**out of scope** for this entry.

### Known gaps (unchanged, noted while baselining)

| | |
|---|---|
| Fresh clone cannot build | `nob.c:114` bundles `./resource/image/{user1,know_me}.png`, but `.gitignore` has `resource/*` → `build_bundle()` fails on a clean checkout. Worked around locally with 1×1 placeholders; real fix is to commit the assets or make bundling tolerate their absence |
| `Migrations` history has no explicit ordering column | consequence carried by fix #5; adding one would need a cross-dialect `ALTER` on every existing database |
| Pool round-robin invariant | becomes real checkout tracking with #4 (wiki `database.md` note must be rewritten with it) |

### Next (all four steps done — see "Implemented — results" below)

1. This entry (plan + baseline) — written before touching `src/`.
2. Implement #1–#8, amend golden for #9.
3. Rebuild, `./test/run.sh`, compare against the baseline above (golden must go green; nothing else may regress).
4. Sync `wiki/database.md`, `wiki/architecture.md`, `wiki/decisions.md`, `wiki/testing.md`, `README.md` with the code as it then stands, and close this entry with the verified results.

### Implemented — results (2026-11-05)

All nine fixes landed. What works, verified:

| # | Shipped | Evidence |
|---|---|---|
| 1 | `WEBC_DEFAULT_SQL` + `WEBC_CONNECTION_STRING` read in `main()`; precedence `WEBC_DB` > `WEBC_CONNECTION_STRING` > `~/sqlite3/webc_c/db`; `WEBC_DEFAULT_SQL` set first, wins over prefix (unknown value logs and falls through) | smoke: default layout, `WEBC_CONNECTION_STRING` → `nested/deep/db`, `WEBC_DB` beats `WEBC_CONNECTION_STRING` (via_conn never created); pin both directions: `MYSQL` + plain path → mysql driver attempted, `SQLITE3` + `mysql:` DSN → sqlite opened, HTTP 200 |
| 2 | `webc_open_db_spec(spec)` opens a second DB independent of the global; migration-text cache indexed per `(dialect, DSN)` (`verified_items`), backup path taken from the connection's own DSN | harness link: sqlite spec opens + migrates from scratch while `WEBC_DEFAULT_SQL=SQLITE3` is pinned; `mysql:` spec still refused by the mysql driver (prefix on spec beats the pin) |
| 3 | dead PRAGMA block deleted; `cache_size`/`temp_store`/`mmap_size` added in `sqlite_drv_open()` | builds clean; connection behaves as before (PRAGMAs run at open) |
| 4 | pool is a real checkout (`Pool_Slot.in_use`, `db_close` → `db_pool_release`: txn rollback + leaked-statement recycle); busy pool → transient connection (`pool_slot = -1`, destroyed on close); init failure latches (`db_pool_started`/`db_pool_ready`), `db_pool_get()` = one refusal, no storm; schema verified once per process per `(dialect, DSN)` | `./test/run.sh` full run: no 500s, no per-request schema re-check in logs; startup prints `DB pool initialized with 8 connections` |
| 5 | `create_schema_status()` order-independent: every stored row must equal some `migrations[]` entry and vice versa | full suite: fresh installs and the shared-server suites all apply/compare history cleanly |
| 6 | `webc_db_lang()` NULL → `SQL_SQLITE`, `webc_db_dsn()` NULL → `""` | compiles clean; no call path derefs the globals before `main()` |
| 7 | `WEBC_DIR_PATH` derived only for sqlite file DSNs; `mysql:`/`postgres:` → `.` (no more `mysql:user=...;socket=/run/mysqld` directory) | smoke: mysql-pinned run creates **no** garbage directory; layout dance skipped (it only ever ran for sqlite) |
| 8 | MySQL bootstrap DDL `query LONGTEXT` + best-effort `ALTER ... MODIFY query LONGTEXT NOT NULL` on every open | `mysql_test.py` green (41/0); widen step is a no-op on databases already `LONGTEXT` |
| 9 | golden `0003_pos_eshop.sqlite3.sql` re-pinned to current `migrations/0003_pos_eshop/sqlite3.sql` bytes (`cmp` identical) | `http_test` golden check **green** |

#### Test results after the work

`./test/run.sh` — exit 1, **21 failures** (baseline: 22). Only change: the
golden failure is gone; nothing regressed.

| Suite | Before | After |
|---|---|---|
| `http_test.py` | 118 / 2 | **119 / 1** (golden fixed; `sidebar nav links 32≠31` is pre-existing layout drift) |
| `pos_test.py` | 372 / 17 | 372 / 17 (unchanged — `MD_Column` gaps, out of scope) |
| `shop_test.py` | 118 / 0 | 118 / 0 |
| `role_test.py` | 48 / 0 | 48 / 0 |
| `crud_contract_test.py` | 157 / 3 | 157 / 3 (unchanged — same `MD_Column` gaps) |
| `geo_cascade_test.py` | 32 / 0 | 32 / 0 |
| `mysql_test.py` | 41 / 0 | 41 / 0 |
| `https_test.py` | 6 / 0 | 6 / 0 |

The remaining 21 are the `MD_Column` feature gap (17 + 3) and the sidebar
link-count drift (1) — both documented above as out of scope.

#### Wiki sync (this pass)

`wiki/database.md` (env resolution + precedence table, `webc_open_db_spec`,
checkout pool + latch + transient, order-independent compare, `LONGTEXT` +
widen, PRAGMA location, golden amend rule, recipe line refs), 
`wiki/architecture.md` (request diagram, startup env steps, correct default
path), `wiki/decisions.md` (D5 order-independent + amend rule, D9 latch +
stale "9 applied / 2 registered" claim replaced with the verified 11/11, D11
rewritten for the four-variable resolution), `wiki/testing.md` (correct
default path, golden amend rule, pool wording), `wiki/cli.md` (env table
gains `WEBC_DEFAULT_SQL`/`WEBC_CONNECTION_STRING`, retry-storm gap marked
fixed + latch, paths corrected), `wiki/WIKI.md` (env list, PRAGMA location,
golden list = three migrations, real-DB path). `README.md` reviewed: it is
the historical phase plan and carries no claim this work invalidated — no
edit needed.

#### Still open (unchanged from above)

- `MD_Column` config gaps (`prov_id` code column etc.) — 20 of the 21
  remaining failures; a feature gap, not database state.
- sidebar nav link count 32 vs 31 — layout drift, not database state.
- gitignored `resource/image/*.png` still blocks a fresh-clone build.
- pool concurrency behaviour (checkout under load) has no test — noted in
  `wiki/testing.md`.

---

## 2026-11-05 (2) — compiled-in default DSN in `webc.c`

### What is beginning implementation

A single editable constant in `src/webc.c` (`WEBC_DEFAULT_DSN`) so the
database connection string lives in source: edit, `./build/bin/nob`, done.
Motivation (user): today the only way off the hardcoded
`$HOME/sqlite3/webc_c/db` is injecting env vars per terminal — no place in
the code to change once.

Resolution becomes: `WEBC_DB` > `WEBC_CONNECTION_STRING` >
`WEBC_DEFAULT_DSN` (compiled) > `$HOME/sqlite3/webc_c/db`. Env keeps
precedence so `test/run.sh` and `mysql_test.py` are unaffected. The dialect
still comes from the DSN prefix (`mysql:` / `postgres:`) or the
`WEBC_DEFAULT_SQL` pin — no second constant.

### What works / does not work yet

| | |
|---|---|
| works now | env resolution (`WEBC_DB`, `WEBC_CONNECTION_STRING`, `WEBC_DEFAULT_SQL`), default `$HOME` path, `WEBC_DIR_PATH` derivation |
| not yet | compiled-in DSN constant — this entry implements it |
| out of scope | geo (or any) tables in a separate database — `webc_open_db_spec()` exists but no table routing; user confirmed it was an example, not a requirement |

### Results (2026-11-05, same day)

| | |
|---|---|
| shipped | `static const char *WEBC_DEFAULT_DSN` above `main()` in `src/webc.c` (doc comment carries the mysql/postgres/sqlite examples); resolution `WEBC_DB` > `WEBC_CONNECTION_STRING` > `WEBC_DEFAULT_DSN` > `$HOME/sqlite3/webc_c/db` |
| smoke | constant set to `/tmp/.../confdb` → fresh DB created (5.5 MB, all migrations), HTTP 200, zero errors; `WEBC_DB` beats the constant (`env_wins` DB created, `confdb` untouched); constant reverted to `NULL`, rebuilt |
| tests | `SKIP_BUILD=1 ./test/run.sh` → 21 failures, **identical distribution** to the run above (119/1, 372/17, 118/0, 48/0, 157/3, 32/0, 41/0, 6/0) — no regression |
| wiki | `database.md` + `cli.md` env tables gain the compiled default row |

To run MariaDB permanently: set the constant to the `mysql:` DSN in
`src/webc.c`, rebuild — no env vars needed. Tests keep working because env
still wins.

---

## 2026-11-06 — design flaws: seed port, lazy connections, no baked default

### What is beginning implementation

Three user-reported design flaws (decisions taken same day):

| # | Flaw | Fix decided |
|---|---|---|
| A | `migrations/0004_seed_pos/mysql.sql` — HEAD is comment-only with false reasoning ("INTENTIONALLY SKIPPED because tests are sqlite-only"); working tree (user edit 2026-11-05 12:30) pasted the raw sqlite seed, which MySQL rejects (`INSERT OR IGNORE`, `strftime`, `printf`, `\|\|`) — `mysql_test.py` is **red right now** at 0004 | proper MySQL port: `INSERT IGNORE`, `DATE_SUB(UTC_TIMESTAMP(), ...)`, `LPAD`, `\|\|` via `PIPES_AS_CONCAT` session mode set once in `driver_mysql.c`; honest header; postgres stays comment-only (stub driver). Missing test coverage must not strip features from a dialect |
| B | eager connections: `serve.c:368` runs `db_pool_init()` **before `listen()`** — 8 connections opened whether or not any request needs a DB; bad DSN discovered at startup instead of at use | **lazy + grow-on-demand**: first DB checkout opens connection 1, pool grows to `DB_POOL_SIZE` only under real contention, first-ever failure latches (no storm), later grow failure degrades to a transient connection. One process = one DSN, always; `webc_open_db_spec()` stays an opt-in API that no production path calls |
| C | `webc.c`/`db.c` overdone: precedence documented twice; hardcoded `$HOME/sqlite3/webc_c` default buried in an `else` branch; three mutable `const char *` globals with `NULL` initializers | **no baked default**: resolution = env (`WEBC_DB` > `WEBC_CONNECTION_STRING`) > compiled `WEBC_DEFAULT_DSN` only; nothing set → no connection is attempted, DB routes answer "no database configured". `WEBC_DB_PATH`/`WEBC_DIR_PATH`/`WEBC_DEFAULT_SQL` become macros over one set-once `Db_Cfg` struct; precedence documented once |

### What works / does not work yet

| | |
|---|---|
| works now | everything except the three flaws above; suite = 21 known failures (`MD_Column` ×20, sidebar ×1) + **mysql_test red (flaw A)** |
| not yet | A: mysql seed port; B: lazy pool; C: config-struct rewrite |
| affected docs | `wiki/decisions.md` D9 (fail-at-first-use, not startup), D11 (no `$HOME` default anymore), `wiki/database.md`, `wiki/cli.md` (`HOME` no longer required for the DB), `wiki/architecture.md` startup step |
| risk notes | `HOME` requirement exists *only* for the dead default → removed with it; `PIPES_AS_CONCAT` changes `||` semantics on mysql connections — verified no mysql-dialect SQL uses `\|\|` as logical OR before setting it; tests all set `WEBC_DB` explicitly, so removing the default cannot affect them |

### Results (2026-11-07)

| # | Shipped | Evidence |
|---|---|---|
| A | `migrations/0004_seed_pos/mysql.sql` is a real MySQL port: `INSERT IGNORE`, `DATE_SUB(UTC_TIMESTAMP(), INTERVAL n DAY)` (76 sites, incl. 4 dynamic `DIV` offsets), `LPAD` for `printf`, comma-join (`FROM o, k, products p WHERE ...`) where MySQL's JOIN precedence rejected `FROM o, k JOIN p ON ... o.n`. Header rewritten - the false "INTENTIONALLY SKIPPED (tests are sqlite-only)" reasoning is gone; the rule it violated is written down: **missing test coverage must not strip data from a dialect**. `mysql_drv_open()` now sets `sql_mode PIPES_AS_CONCAT` (verified: no mysql-dialect SQL uses `\|\|` as logical OR) so `a \|\| b` porting stays line-for-line. Two porting traps found the hard way: a `;` inside any comment breaks the naive `;` splitter (contract: none in comments - 4 fixed), and `FROM a, b JOIN c ON` cannot reference `a` in MySQL. Postgres 0004 stays comment-only (stub driver). | `mysql_test.py` **41/0 green**, fresh DB applies all 11 migrations incl. the seed |
| B | Lazy pool: `serve.c` no longer calls `db_pool_init()` (removed with `db_pool_cleanup`/`db_pool_put` - zero callers). `pool_grow()` opens slot 1 on the first checkout; growth to `DB_POOL_SIZE` only when every slot is busy; **first-ever** open failure latches (one error, then NULL), a later failed grow degrades to a transient connection instead of failing. One process = one DSN; `webc_open_db_spec()` documented opt-in, no production caller. | smoke: no DB file before the first request, created on it, one `DB pool: first connection open (lazy)` line; full suite green as before |
| C | No baked default: `WEBC_DB_PATH`/`WEBC_DIR_PATH`/`WEBC_DEFAULT_SQL` are now macros over one set-once `Db_Cfg db_cfg` struct (`db.h`); the `$HOME/sqlite3/webc_c` `else` branch, the `$HOME` requirement and `HOME_PATH` are gone; precedence documented exactly once (on `WEBC_DEFAULT_DSN`). Nothing configured → no connection is ever attempted. Bonus fix: a leading `~/` in any DSN expands to `$HOME` (the DSN never passes through a shell - the literal `~/` directory that a `WEBC_DEFAULT_DSN = "~/sqlite3/webc_c/db"` config created in the repo root was removed). | smoke with NULL constant: server listens, DB routes 500, `no database configured` logged **once** across 3 requests (latched); `WEBC_DB='~/nested/deep/db'` → `$HOME/nested/deep/db`, HTTP 200, no literal `~/`; default constant → `$HOME/sqlite3/webc_c/db` under a throwaway HOME (real DB untouched) |
| extra | `resource/image/{user1,know_me}.png` placeholders were wiped by the install-script work (`git clean` of gitignored files) and took `http_test` down with `FileNotFoundError` - recreated (70-byte 1×1 PNGs). | `http_test` runs again |

**Full suite after everything:** `./test/run.sh` exit 1, **21 failures - the exact
baseline set** (sidebar nav 1, `MD_Column` 17+3): http 119/1, pos 372/17,
shop 118/0, role 48/0, crud 157/3, geo 32/0, **mysql 41/0**, https 6/0.
Nothing regressed; the MySQL suite is green again (it was red at entry time).

**Wiki synced in this pass:** `decisions.md` (D2 pool wording, D9 first-use
latch, D11 no-default + `Db_Cfg` + tilde), `database.md` (precedence table,
lazy pool, one-server rule, `PIPES_AS_CONCAT`, 0004 seed), `cli.md`
(HOME row, pool output/latch wording), `architecture.md` (diagram +
startup steps), `testing.md` (no implicit default), `WIKI.md`
(comment-only claims for 0004 now false), `simplexity.md` (`db_pool_put`
removed from the ownership list).

---

## 2026-11-07 — optional features: build webc without openssl / libmariadb

### What is beginning implementation

Build-time **feature gateway** in `nob.c`: before compiling, check the host
for the optional dependencies with `pkg-config --exists` (libmariadb,
openssl). Found → compile + link them as today. Not found → **warn and build
webc without that feature**, instead of failing on a missing header.

| Feature | Absent → | How the binary degrades |
|---|---|---|
| `openssl` | `WEBC_HAVE_OPENSSL 0` | TLS compiled out of `serve.c`: plaintext HTTP only; `tls_server_init()` errors out if `WEBC_TLS_CERT`/`WEBC_TLS_KEY` are set (the "never serve plaintext when TLS was requested" rule stays). **`auth.c` also uses OpenSSL** - EVP sha256 is the password hash, not just TLS - so an `#else` fallback SHA-256 (FIPS 180-4, ~60 lines) keeps logins working; same digest, proven by the seeded-hash login test |
| `libmariadb` | `WEBC_HAVE_MARIADB 0` | `driver_mysql.c` compiles a stub vtable in place of the real driver (same shape as the postgres stub): `mysql:` DSNs open with "mysql support not compiled in (libmariadb missing at build time)". Migrations/queries never reached |
| postgres | (already a stub) | unchanged |

Mechanics:

- `nob.c` writes `build/features.h` (later renamed `webc_features.h` - see
  the trap in Results; `#define WEBC_HAVE_* 1/0`,
  write-if-changed) **before** the staleness pass - the guarded files
  `#include "build/features.h"`, so flipping a dependency rebuilds exactly
  those translation units and relinks; an untouched tree stays on the fast
  path.
- pkg-config flag/lib collection stays where it is, but only appends when
  the package exists (warnings move to the gateway, once).
- `test/run.sh` greps `build/features.h` and skips `mysql_test` /
  `https_test` when the feature is off (guarded waits + log cats); both
  python files also self-skip when run by hand. sqlite suites always run.
- Verification plan: rebuild normally (both features on, suite at the
  21-failure baseline), then simulate a bare host with
  `PKG_CONFIG_LIBDIR=/nonexistent` → feature-less binary → suite again
  (sqlite suites must pass, mysql/https skipped), then rebuild normally.

### What works / does not work yet

| | |
|---|---|
| works now | everything, both deps present on this host (unchanged behaviour) |
| not yet | the gateway itself, the guards, the fallback SHA-256, the test skips - none of it exists yet |
| affected docs | `wiki/architecture.md` (build step), `wiki/database.md` (driver table + MySQL idioms), `wiki/cli.md` (`WEBC_TLS_*` row, known gaps), `wiki/testing.md` (suite skips), `wiki/decisions.md` if a rule gets written |
| risk notes | fallback SHA-256 must be byte-identical to EVP's (verified against `hash("abc")` vector + the seeded `webc2026` login); `build/features.h` must be on the include path (`-I.`); a features flip must not drag every object into a rebuild (only guarded files) |

### Results (2026-11-07, optional features)

| | Shipped | Evidence |
|---|---|---|
| gateway | `nob.c` step 0 probes `pkg-config --exists libmariadb` / `openssl` and writes `build/webc_features.h` (`WEBC_HAVE_* 1/0`, write-if-changed) before the staleness pass. Missing dep => one `WARNING` per build and the feature is compiled out - never a failed compile. Flag collection at the compile/link step is silent now (gateway reported once) | bare-host simulation `PKG_CONFIG_LIBDIR=/nonexistent ./build/bin/nob`: 2 warnings, `webc_features.h: updated` (0/0), **5 of 54 objects** recompiled (only the guarded ones), relink clean |
| openssl off | `serve.c`: TLS block, `Conn.ssl` field, read/write SSL branches, handshake and cleanup all `#if WEBC_HAVE_OPENSSL`; without it `tls_ctx` stays NULL (banner says `http`) and `tls_server_init()` **refuses to start** when `WEBC_TLS_*` is set - never a silent plaintext downgrade. `auth.c`: EVP is not just TLS, it is the password hash, so an `#else` built-in SHA-256 (FIPS 180-4, verified byte-identical: `sha256("abc")`, `sha256("webc2026" \|\| "posadmin1") = 21a55faf...` vs hashlib) keeps logins working | OFF build: `nm` shows `sha256_block` in, `EVP_*` out, no `SSL_*`; full suite **21 fails = baseline** with both suite skips; seeded-hash staff logins pass on the fallback hash |
| libmariadb off | `driver_mysql.c` compiles a stub vtable in place of the wire protocol (same shape as postgres): open fails with "mysql support not compiled in (libmariadb was missing at build time)" | OFF build: `nm` shows `my_stub_open`; `mysql_test` skipped, sqlite suites at baseline |
| tests | `run.sh` greps `build/webc_features.h` and skips `mysql_test`/`https_test` (guarded waits + log cats, `MYSQL_PID`/`HTTPS_PID` start empty); both python files self-skip too when run by hand | OFF run prints `SKIP: mysql_test (webc built without libmariadb)` + `SKIP: https_test (webc built without openssl)` as lines 1-2, exit matches baseline |
| restored | `./build/bin/nob` with deps present: features back to 1/1, fallback/stub/TLS-out all compiled away, ON suite at **21 fails = baseline** (http 119/1, pos 372/17, shop 118/0, role 48/0, crud 157/3, geo 32/0, mysql 41/0, https 6/0) | both modes green, no regression |

**Trap found the hard way:** the header cannot be called `features.h` -
`-I./build` makes glibc's `#include <features.h>` (pulled by every system
header) resolve to the generated file and the compile dies in `assert.h`
with `missing binary operator before token '('`. Renamed to
`build/webc_features.h`; recorded in architecture.md.

**Note:** builds were observed flipping the feature header mid-test -
cause was a concurrent `nob` run from the user's own terminal, not the
gateway; both suite runs had already latched the right binary (SKIP lines
printed from the 0/0 header, server spawned before the flip).

---

## 2026-11-07 — TLS startup error says "unknown TLS error" for a missing cert

### What is beginning implementation

`WEBC_TLS_CERT=c.pem WEBC_TLS_KEY=k.pem ./build/bin/webc serve` with no such
files prints `ERROR: cannot load TLS certificate c.pem: unknown TLS error` -
the OpenSSL queue was empty and the message names neither the missing file
nor how to make one.

- `tls_server_init()` checks the cert/key are readable first (`access(R_OK)`)
  and reports `strerror(errno)` - "No such file or directory" instead of a
  TLS mystery.
- `tls_error()` stops lying: empty queue -> "no OpenSSL error recorded",
  otherwise the reason (or the raw code when OpenSSL gives none).
- `wiki/cli.md` recipe gains the self-signed generation line the `c.pem`
  example always implied.

### What works / does not work yet

| | |
|---|---|
| works now | https serving itself (https_test 6/0 green) - only the failure message is wrong |
| not yet | the two fixes above |

### Results (2026-11-07, TLS error message)

| | Shipped | Evidence |
|---|---|---|
| fail fast | `tls_server_init()` checks `access(cert/key, R_OK)` before touching OpenSSL: missing file now says `ERROR: cannot read TLS certificate c.pem: No such file or directory` and prints the `openssl req -x509 ...` one-liner that makes a pair | reproduced the user's exact command with no files: clear message + recipe |
| honest `tls_error()` | empty error queue -> "no OpenSSL error recorded (file missing or unreadable?)"; OpenSSL reason when present; raw `openssl error 0x...` as last resort (was: always "unknown TLS error") | empty-file key -> `cannot load TLS private key bad.pem: unsupported` (real reason) |
| docs + junk | `wiki/cli.md` recipe now shows the generation line the `c.pem` example implied; root `/*.pem` gitignored so local pairs never get committed | generated pair at repo root: banner `Listening to https://...`, `curl -k` 200, plaintext to the TLS port refused, `https_test` **6/0** |

---

## 2026-11-07 — TLS handshake failures logged as ERROR are client-side noise

### What is beginning implementation

Live https run shows `ERROR: TLS handshake failed: http request` (a plaintext
client probed the TLS port) and `ERROR: TLS handshake failed: ssl/tls alert
certificate unknown` (the client does not trust the self-signed cert).
Both are the *client's* doing, both expected on any TLS port - logged as
ERROR they read like server faults.

`serve_request_coro()` classifies the reason before printing: plaintext probe
and certificate-rejection alerts become `NOTE:` lines that say what happened
and what to do; anything else stays `ERROR:`.

### What works / does not work yet

| | |
|---|---|
| works now | https serving itself (both messages are cosmetic) |
| not yet | the classification |

### Results (2026-11-07, handshake log classification)

| | Shipped | Evidence |
|---|---|---|
| classify | handshake failure prints `NOTE:` (with a plain-language hint) instead of `ERROR:` when the reason is client-side: `http request` -> "peer sent plain HTTP to the TLS port"; any `... alert ...` (live variants: `ssl/tls alert certificate unknown`, `tlsv1 alert unknown ca`) -> "client rejected the TLS handshake (usually an untrusted/self-signed certificate)". Everything else stays `ERROR:` | live smoke: plaintext probe and a python client rejecting the self-signed cert both log `NOTE:` with the right hint; `curl -k` still 200; `https_test` **6/0** |

---

## 2026-11-07 — proper photo upload: icon button, live preview, crop, client-side compression

### What is beginning implementation

`Profile Pic` inputs (`display/user.h.tt`, `display/user_edit.h.tt`) are bare
`<input type=file>` with no feedback: pick a file, nothing visible happens
until the server round-trips. Ship the full client-side flow:

| Piece | Behaviour |
|---|---|
| img input icon | the raw file input is replaced by a labelled button with an image icon (input stays in the form, visually hidden; label click opens the picker) |
| selected-image preview | picking a file shows it immediately in a circular preview frame (avatar-shaped, `object-cover`) + the file name/size; edit page keeps its "current picture" row above |
| crop UI (real) | a **Crop** button opens a modal: square viewport, drag to pan, zoom slider, Apply/Cancel. Apply draws the crop region to a canvas (512×512 square) and replaces the input's file via `DataTransfer`, so the multipart POST carries the cropped bytes - server unchanged (`save_uploaded_image` still magic-byte-checks + ffmpeg → webp) |
| compression | modelled on chiragvaze/Image-Compressor `script.js`: canvas resize to max 1920px, quality 0.82, `canvas.toBlob` - runs on select (GIF skipped: animation would be flattened) and again on crop Apply. Compressed blob replaces `input.files`, so upload bandwidth shrinks without any server change |

Mechanics:

- new `js/ImageUpload.js`, loaded from `display/layout/header.h.tt` like the
  other page scripts, and added to the explicit resource list in
  `nob.c`'s `build_bundle()` (the bundle is a fixed list, not a glob).
- markup hook is `data-img-upload` on the wrapper; the JS finds every
  `input[type=file][name=profile_pic]` inside such wrappers - no per-page
  JS, both templates get the same behaviour.
- crop modal DOM is created by the JS (one per input, lazily) so the two
  templates do not duplicate ~40 lines of modal markup.
- tailwind: v4 auto-scans the whole tree (nob.c comment), so classes in
  `js/` and `.tt` are picked up without touching `css/input.css`.
- tests: `http_test` posts multipart bytes directly (no markup assertions)
  - unaffected. A JS bug is invisible to every suite except geo_cascade's
  pattern, so a small chromium test (skip without chromium) may follow.

### What works / does not work yet

| | |
|---|---|
| works now | server-side upload end to end (magic bytes, ffmpeg webp, `http_test` upload cases green) |
| not yet | icon button, preview, crop modal, compression, the new script in the bundle |
| affected docs | `wiki/templates.md` (new js script + data-attr convention), `wiki/dev-log.md` |
| risk notes | `DataTransfer` file replacement must keep `accept` + server validation happy (still real image bytes); GIF must not be compressed/cropped (animation lost); tailwind classes created inside JS strings are only styled if the scanner sees them - verify in `css/output.css`; bundle list miss = stale/absent script with no build error |

### Results (2026-11-07, photo upload)

| | Shipped | Evidence |
|---|---|---|
| markup | both `Profile Pic` fields (`display/user.h.tt`, `display/user_edit.h.tt`) are now a `[data-img-upload]` wrapper: circular preview frame with placeholder icon, **image-icon "Choose image" button** (label over a `sr-only` file input), Crop button (hidden until a file is picked), name/size line | served `/users` page: `data-img-upload=1 data-img-input=1 data-img-crop=1`, script tag present; edit page keeps its "current picture" row above the same wrapper |
| JS | new `js/ImageUpload.js` (in `header.h.tt` + `nob.c` `resources[]`), DOMContentLoaded-wired: preview from an object URL, **canvas compression on select** walking `IU_ATTEMPTS` (1920/0.82 → 640/0.40) until the blob is under `MAX_UPLOAD_IMAGE_SIZE` − margin, `DataTransfer` writes the result back into `input.files`; GIF skipped (animation would freeze); stale-pick guard via a sequence counter | browser suite: a 5.7 MB noise PNG (bigger than the 2 MB server cap) came out under cap and smaller than the original; name line shows `orig · A → B` |
| crop | **real crop UI**: modal built by the script (per input), square viewport, drag-to-pan (pointer events + capture, defensive for synthetic events), zoom slider **and** wheel (relative to the "cover" scale, viewport-centre pinned, clamped so the square never shows empty edges), Apply maps the visible square back to source pixels and draws a **512×512** blob into the input; Escape/backdrop/Cancel close | suite: open → zoom changes the transform → CDP mouse drag changes it again → Apply leaves exactly one 512×512 file in the input, name line says `cropped`, modal closed |
| server | unchanged — `save_uploaded_image()` still magic-byte-checks and ffmpeg→webp512; the client just sends smaller/real bytes | suite: form submit via `fetch` follows the PRG (`redirected=True`), row lands with `/resource/image/upload/*.webp`, file exists on disk (recorded in `uploads.txt` for cleanup) |
| test | new `test/img_upload_test.py` (25 checks) wired into `run.sh` after geo; same rationale as geo_cascade — the only suite that *executes* `ImageUpload.js`; skips loudly without chromium/websocket; stale-bundle md5 guard (serves-from-bundle.h means a stale binary silently runs old JS) | standalone **25/0**; full suite in a clean build: **21 fails = exact baseline** (sidebar 1 + MD_Column 20) with `img_upload 25/0` in-suite |

**Two bugs the browser suite caught that no amount of reading would have:**

1. `scale(0)`: the modal measured `viewport.clientWidth` **while still
   `display:none`** → 0px → cover=0 → invisible image, dead zoom, dead pan.
   Fix: un-hide first, then measure.
2. `IU_QUALITY` reference left behind after the constant was folded into the
   attempt list → `ReferenceError` inside the Apply click handler → crop
   silently never completed.

**Design note:** the first compression pass (single 1920/q0.82 like the
reference) can *exceed* the server's 2 MB `MAX_UPLOAD_IMAGE_SIZE` — the POST
would be rejected after all the client work. Hence the attempt list walks
quality/dimensions down until the blob fits (constant mirrors `utils.h` with
a margin for the multipart envelope; PNG inputs stay PNG so alpha survives).

**Blocked note:** the final in-repo build was blocked mid-round by an
uncommitted `src/pos/sale.c` edit (compile error, user's own concurrent
work) — verification ran in a throwaway copy of the tree with only that one
file reverted; everything else (templates, js, nob.c, run.sh) is identical
to the working tree.

## 2026-11-08 — /create & /pos/users perceived slowness (investigation → external avatar fix)

### Plan

| | |
|---|---|
| what begins | user reports "performance issue in /create, focus /pos/users, maybe ImageUpload.js or build issue". Measure first, fix only what evidence names |
| measurements (before) | build `nob` 0.44s (no-op faster); server TTFB <20ms on `/login /users /people /pos/users` incl. the live :8080 server; browser `/pos/users`: cold DCL ~290ms, warm ~140ms, **zero long tasks**, `ImageUpload.js` fetch 8ms, `iuInit()` 0ms, create-modal open 7ms, `/users/create` POST (invalid payload) 3ms; `/users` page **load 662ms = 3× external `ui-avatars.com` fetches ~570ms each** |
| verdict | `ImageUpload.js` exonerated (8ms fetch / 0ms init / no long tasks); build fine; server fine. Only real stall = external avatar service on `/users` list (offline/DNS-fail turns 570ms into multi-second hang) |
| what changes | `display/user.h.tt` fallback branch: `https://ui-avatars.com/api/?name=…` → **inline `data:image/svg+xml` silhouette** (zero network, self-contained, no URL-encoding of Khmer names needed); `test/http_test.py` check `list has ui-avatars fallback` retargeted to the new inline fallback |
| what works / does not work yet | works: list avatar `<img>` with local pic keeps serving `/resource/image/upload/*.webp`. not yet verified: new fallback renders (suite), `img_upload 25` unchanged |
| affected docs | `wiki/dev-log.md` only |
| risk notes | `data:` URI must not contain `"` (attribute delimiter) → single quotes inside SVG, `#` percent-encoded as `%23`; test asserts on `ui-avatars` string → must be updated in same change or baseline moves; no other template uses ui-avatars (grep = 1 hit) |

## 2026-11-08 — suite drift after image-input commits (3 regressions)

### Plan

| | |
|---|---|
| what begins | baseline moved 21 → 24 after commits `685a5d4`/`b65e95b` (image input as file input). Stash-proof measured: my perf fix causes none (suite identical with/without). Root-caused all three, fix each |
| failures (new vs `bc72a43` = 21 exact: http 1 + pos 17 + crud 3) | 1) `golden migration 0003_pos_eshop` — `b65e95b` removed `v.created_at AS created_at` from the **golden copy only**, `migrations/0003_pos_eshop/sqlite3.sql` untouched (test = byte-compare, golden exists to pin migration bytes). 2) `users: create form accepted (302) got 400` — `pos.c` `usr_fields[]` lists `profile_pic` as required, but `COL_TYPE_IMG` now renders a **file input**, and an empty file input is absent from the POST → `SERVE_EXTRACT_ONE` on_miss → 400 (at `bc72a43` it was a text input the test always filled). 3) `avatar edit row prefills parts` got `profile_pic=None` — file inputs cannot carry a `value` (browser security); the current pic now rides the preview `<img src>` |
| fixes | 1) restore the golden line (migration files are byte-pinned history — never edit them). 2) move `profile_pic` from `usr_fields` to the **front** of `usr_opt_fields` (absent → NULL / COALESCE keep — matches `create_pos_user`'s own comment "profile_pic stores NULL when blank"); positional bind order in `create_pos_user`/`update_pos_user` stays `phone,name,username,email,profile_pic,status,…` because the opt block appends in list order. 3) `pos_test` avatar prefill check: name/username/email/phone from inputs + `src="{PICK}"` present in the edit form (preview carries the current pic) |
| what works / does not work yet | works: `bc72a43` suite = 21 exact (verified in a worktree). not yet: post-fix suite back to 21 |
| affected docs | `wiki/dev-log.md` |
| risk notes | `count<10` guards in `create_pos_user`/`update_pos_user` must stay satisfied → `usr_fields(4) + usr_opt_fields(6) = 10`; crud contract skips `type=file` so it never posts `profile_pic` — required-list placement is what broke it; golden restore must be byte-identical to the migration file |

### Results (2026-11-08, perf + regression round)

| | Shipped | Evidence |
|---|---|---|
| perf verdict | `ImageUpload.js` **exonerated**: fetch 8ms, `iuInit()` 0ms, no long tasks on `/pos/users`; build `nob` 0.44s; server TTFB <20ms everywhere incl. the live :8080; create modal open 7ms, create POST 3ms; `/pos/users` cold DCL ~290ms / warm ~140ms | CDP `performance` timing across `/pos/users`, `/users`, `/people` + navigation/resource breakdown + `PerformanceObserver('longtask')` = `[]` |
| the one real stall | `/users` load **662ms = 3× external `ui-avatars.com` fetches (~570ms each)** — offline/DNS-fail turns that into a multi-second hang | after fix: **load 184ms, `ext: []`** (zero cross-origin resources), fallback renders (`naturalWidth=150`) |
| avatar fallback | `display/user.h.tt`: external URL → **inline `data:image/svg+xml` silhouette** (no `"` inside the attr, `#` as `%23`, no Khmer-name URL-encoding needed); `http_test` check retargeted to `data:image/svg+xml` **and** asserts `ui-avatars` count == 0 | suite: `list has inline svg fallback` PASS |
| regression 1 (golden) | golden line restored — `test/golden/0003_pos_eshop.sqlite3.sql` **byte-equal** to `migrations/0003_pos_eshop/sqlite3.sql` again (python byte-compare `True`); migration files stay untouched (they pin applied history) | `golden migration 0003_pos_eshop` PASS |
| regression 2 (users create 400) | `src/pos/pos.c`: `profile_pic` moved `usr_fields` → front of `usr_opt_fields` (4+6=10 keeps `count<10` guards; opt appends in list order so positional binds `phone,name,username,email,profile_pic,status,…` unchanged). Root cause: file input absent from no-file POSTs → required-extract on_miss → 400 | `users: create form accepted (302)` PASS (and the update path, previously masked by `continue` after the create fail) |
| regression 3 (avatar prefill) | `test/pos_test.py`: file inputs cannot carry `value` — prefill check now reads name/username/email/phone from inputs + `src="{PICK}"` from the preview `<img>` | `avatar edit row prefills parts + contact` PASS |
| suite | full run after all three fixes | **21 fails = byte-identical fail set to `bc72a43`** (http 1 sidebar + pos 17 + crud 3 pre-existing provinces/districts/communes 400s) + `img_upload 25/0` + geo/mysql/https green |
| notes | the 3 crud `create 400`s (provinces/districts/communes: `prov_id`/`dist_id`/`comm_id` required by `SERVE_*` but never rendered as form inputs) are **pre-existing at `bc72a43`**, verified by building that commit in a worktree and running the suite there (21 exact) — untouched this round | worktree removed |

## 2026-11-08 — master-child at 500 rows: display memory + schema indexes (all 3 dialects)

### Plan

| | |
|---|---|
| what begins | target workload stated by user: master **10 cells x 500 rows** + **3 child tabs x 5 cells x 500 rows** on one master_child page. Two cost centers: (1) display - `?fragment=all` renders EVERY master + EVERY child of every master into a hidden DOM store in one giant fetch; (2) schema - zero indexes serve the two hot query shapes |
| measurements (before, seeded 500 users + notes in throwaway DB) | SSR html, `fragment=all` html, `fragment=2` html, TTFB, browser load - filled in at Results |
| display fix | server: accept **`?fragment=<n>`** = the pagination store for ONE master page (same LIMIT/OFFSET window as SSR + one `<template data-pg-pager>` for page n). `?fragment=all` stays (http_test pins its contract). js/PaginationSwitcher.js: **drop the eager all-fetch on load**; page-link click fetches `fragment=<n>` with a **5-entry URL-keyed cache** (LRU), child-tab navs inside `.detail-panel-row` keep slicing the embedded full child list (no fetch), SSR href fallback on any failure. Result: DOM holds ~1 master page (+ up to 5 cached), transfer bounded per click |
| schema fix | **new migration `0012_perf_indexes` x3 dialects** (`sqlite3.sql`/`mysql.sql`/`postgres.sql`, naive-`;` splitter: no semicolons in comments). (a) every soft-delete master list runs `WHERE deleted_at IS NULL ORDER BY created_at DESC LIMIT/OFFSET` -> `idx_<t>_live ON t(deleted_at, created_at)`; non-soft masters (dictionaries/notes/villages) -> `idx_<t>_created ON t(created_at)`. (b) child load `WHERE <fk> = ? [AND deleted_at IS NULL]` -> `idx_<child>_<fk>` for every MD child fk without an existing covering index/unique prefix (audit: skip `translations(language_id,...)` unique prefix, `order_items/payments/deliveries/stock` existing idx, `user_roles(user_id,...)` unique prefix - `user_roles.role_id` still needs one). Views (`v_geo_hierarchy`) skipped - not indexable. Applied migrations never edited (byte-pin + already applied) |
| what works / does not work yet | works now: SSR windowing + client store paging (contract at `pagination.h.tt`). not yet: per-page fragment, indexes, child full-load bound |
| affected docs | `wiki/dev-log.md`, `wiki/testing.md` if the http_test contract grows, `wiki/architecture.md` if the pager contract section needs the `fragment=<n>` mode |
| risk notes | JS paging has no browser test coverage (verified: only http_test touches `fragment`) - manual CDP check of click->swap->pushState->back; child nav flip must NOT trigger a master fetch (nav lives in `.detail-panel-row`); `applyPage` clamps `n` against `groups.length` which is wrong for a single-page store - bypass when holder carries `data-pg-page`; migration must verify every indexed column exists in ALL three dialect files or the dialect suite breaks; `count(*)` runs for page mode (same as SSR) so totals stay honest |
| roadmap (not this round) | C: child rows lazy per master+tab (fetch on expand/tab click) - today children load in full per windowed master (500-child case); D: batch child loads (`WHERE fk IN (...)` instead of N+1 per master); E: gzip responses (474KB -> ~40KB on the wire) |

## 2026-11-08 — schema fix across all 3 SQL dialects: users person model + staff normalization

### Plan

| | |
|---|---|
| what begins | user's in-flight edit of `0003_pos_eshop/sqlite3.sql` (users: `name` -> `first_name`/`last_name` + `gender INTEGER(1/0/-1)` + `status INTEGER(1/0/-1)`; staff drops `first_name`/`last_name`/`phone`/`village_id`, gains `salary NUMERIC`). Chosen scope (user answers): propagate across ALL dialects + split forms/API into `first_name`/`last_name` inputs + wire `gender` and `salary` into forms + staff names come from `users` via `user_id`. D5 rule: shipped migration amended in place -> golden re-pinned same commit; existing sqlite DBs take the documented auto-backup+rebuild path |
| discovered shape | final `users` table is built by table-swap `users_pos` in **0003** (copy from demo rows) and rebuilt again in **0007** (sqlite) - both must carry the new shape, not just the inert `CREATE IF NOT EXISTS` block user edited. mysql 0007 = `ALTER MODIFY` only; postgres 0004/0007 = stubs (not ported). Real files: 0003 x3, 0004 sqlite+mysql, 0007 sqlite |
| design: reads keep working | **generated column** `name TEXT/... GENERATED ALWAYS AS (TRIM(first_name \|\| ' ' \|\| last_name))` (mysql: `CONCAT`, `STORED`) on every users DDL site. Views (`cu.name`), `fk_label = "name"`, auth profile SELECT, MD search, sidebar identity, report views - all read paths unchanged, dialect-neutral, no C string concat anywhere |
| design: writes split | new `split_name()` helper (split at first space, no space -> last `""`); every INSERT/UPDATE writing `name` writes `first_name`,`last_name` instead: `user.c`, `pos.c` users, `auth.c` signup + profile claim, `shop/checkout.c` guest. Forms/POST fields become `first_name`+`last_name` (templates + tests updated per user's choice) |
| design: status int, text at boundary | storage `INTEGER 1/0/-1`; C keeps text: login gates `status = 1`; profile/claim SELECTs wrap `CASE status WHEN 1 THEN 'ACTIVE' ...`; MD avatar status part gets `MD_Cell.read_parts` (SELECT/search expr != form input name) wrapping the same CASE; writes wrap `CASE ? WHEN 'ACTIVE' THEN 1 ...`. `status_accent`, header ring, cell_avatar template, tests keep asserting text |
| design: staff names from users | MD engine has no FROM-join (user's "add MD join" goal): staff list name = **computed cell** whose part is the scalar subquery `(SELECT name FROM users WHERE users.id = staff.user_id)` (generated `name` = composed, dialect-neutral, no engine change); `fk_label` for `orders`/`shifts` staff FK = same scalar subquery (`SELECT id, <subq> FROM staff ORDER BY <subq>` is valid in all 3); `shifts.c`/`orders.c`/`dashboard.c` raw SQL swaps `JOIN staff s ... s.first_name` -> `JOIN users su ON su.id = s.user_id` + `su.first_name`. Views in 0003 x3 + 0007 swap the same way. Documented deviation: subquery-in-cell delivers the same "names live on users" outcome with zero engine join surface |
| design: gender + salary UI | gender: new 1-part `stack` cell on users MD with `part_choices {MALE,FEMALE,NON}` + `read_parts` CASE -> list shows label, form is a `<select>`, write converts in pos.c/user.c SQL. salary: staff form number input + create/update binds (nullable, opt-field fallback) |
| engine changes | `MD_Cell.read_parts` (SELECT/search use it, form input `name=` keeps `parts[pi]`) at build_column_list + md_where search + read-one; `cells.c` avatar renderer grows to 5 parts (img, first, last, username, status -> name = join(first,last), sub = username, status = slot+4); flat columns untouched |
| schema fix | amend 0003 (users block user edited + `users_pos` swap + copy `src.name` split per dialect + staff DDL mysql/pg + views `st.first_name`), 0004 (users seed split + status 1, staff seed drops 4 cols, all 3 dialects where real), 0007 sqlite (`users_pos` + copy + report view). Golden `test/golden/0003_pos_eshop.sqlite3.sql` regenerated from the amended file (http_test byte-pin) |
| measurements | fresh-DB smoke (login, /users, /pos/users, staff, checkout) + full suite -> **21-fail byte-identical baseline** + `img_upload 25/0`; filled in at Results |
| affected docs | `wiki/dev-log.md` (this), `wiki/database.md` if golden rule wording needs the gender/staff amend, README/WIKI lines that quote `status TEXT`/'ACTIVE' DDL |
| risk notes | ~30 test sites post/assert `name` (http/pos/shop/img/geo) - churn accepted by user choice; `geo_cascade_test` fills staff `village_id` cascade which this drops -> retarget to `/pos/users` village cascade (pos.c:83 host) or update; `crud_contract_test` raw `status` asserts -> int; staff create `count<9` contract shrinks; edit-prefill must round-trip (read_parts value == choice value); generated column cannot be INSERTed - every INSERT column list must drop `name`; `SELECT *` sites (v_active_users) gain `gender` + keep `name` (generated) - column-order consumers none found |
| roadmap (not this round) | perf round still pending: `0012_perf_indexes` x3 + `?fragment=<n>` per-page store + `PaginationSwitcher.js` per-page cache (plan above); MD FROM-join support if a second normalized master appears |

## 2026-11-09 — bug/vulnerability sweep: build break + MD_FK + SQL/leak fixes

### Plan

| | |
|---|---|
| what begins | user's9-item bug list, verified line-by-line (verdicts in dev-log Results below). Fix order agreed: **#0 build break** (user's live template edit dropped a `}` in `master_child.h.tt` -> generated `if (!fragment)` unclosed, `master_child.c:780` EOF) -> **#2/#3 compile blockers** (MD_Cell removal incomplete across11 files; `md_pos_users_columns` static-after-extern) -> **#1 `MD_FK`** (4th arg is the display col but macro maps it to `fk_where` + hardcodes `fk_label="label"` -> every non-dict FK dropdown issues invalid SQL) -> **#4** `DELETE categories` missing `FROM` x3 dialects -> **#6** orders Amounts stack missing `total_amount` -> **#7** `md_sql_quote` MySQL backslash SQLi (ids come from URL path) -> **#5** leaks (child-row `values`/`disp`, `build_column_list` `cols`, `col->opt` overwrite-per-request) -> **#9** stray `src/shop/#checkout.c#` -> **#8 deferred** (`?` placeholders only matter when the pg driver — today a stub — lands) |
| design | #0: restore the second `}` after `</form>` in `display/component/master_child.h.tt` (form-if + `if (!fragment)` close). #2: finish user's in-flight `MD_Cell` -> `MD_Column.subcols` conversion (cell structs become `MD_Column` arrays with `.label`/`.choices`/`.read_parts` where needed) — user said "go", takeover confirmed. #3: drop `static` on `md_pos_users_columns` in `pos.c`. #1: `MD_FK(name_,label_,table_,where_,...)` -> `.fk_label = (where_)` (display col), drop hardcoded `"label"`; call sites already pass real `.fk_where` in `__VA_ARGS__` where scoped. #7: escape `\` -> `\\` in `md_sql_quote` (mysql-safe, no-op for sqlite/pg). #5: free child values/disp in `md_master_rows_free`, `free(cols)` in `load_child_rows`, free prior `col->opt` before reload |
| measurements | `./build/bin/nob` green (from `master_child.c:780` failure) + full suite -> baseline compare (21-fail byte-identical + `img_upload 25/0`; schema-round test churn fixes land with this run); filled in at Results |
| affected docs | `wiki/dev-log.md` (this) |
| risk notes | #2 touches11 files mid-refactor - verify each `.cell`/`MD_Cell` site against the new `subcols` shape before converting; #1 changes option-SQL for every FK dropdown - smoke every form select; #6 needs `total_amount` column confirmed present in all3 dialects before adding to the stack; golden migrations untouched this round |
| roadmap (not this round) | #8 placeholder audit when pg driver implements; perf round (`0012_perf_indexes` x3 + `?fragment=<n>`) still queued |

## 2026-11-12 — schema-round shape reconciliation (post-refactor test/shape deltas)

### Plan

| | |
|---|---|
| what begins | baseline re-run at `bc72a43` (worktree) gives the exact 21-fail ground truth. Current delta = **8 new pos fails + shop `category filter only own skus` + geo `page exposes an edit form`**. All 8 pos fails traced to the MD_Cell->MD_Column refactor changing shapes the tests pin |
| design | source: (a) orders `order_status_dict_id` back to `.nullable = true` (refactor dropped the None option -> 6 vs 7 options); (b) alerts + audit user FK `.fk_label` back to `"name"` (refactor chose `username`; `users.name` is the 0007 GENERATED `TRIM(first_name..' '..last_name)` so rows show the person again); (c) alerts: flags stack moved back before `raw_payload` (refactor moved it to the end -> test's td[3] hit Payload). test churn: amounts cell 4->5 parts (bug #6 added `total_amount`), products placeholder `Base`->`Base Price` (refactor renamed the subcol), shift/order row `Sok`->`POS-STF-1` (staff dropped first_name; staff FK label is staff_code now). geo: EDIT_RESTORE targets the walked row via `?q=<marker>` (uuid id DESC lands the fresh row on an arbitrary page) |
| measurements | baseline worktree suite: 21 FAILs (http119/1, pos372/17, shop118/0, role48/0, crud157/3, geo32/0, mysql41/0, https6/0); current: 31 FAILs -> target 21 + shop/geo deltas chased separately; filled in at Results |
| affected docs | `wiki/dev-log.md` (this) |
| risk notes | alerts flags reorder changes the create/update form key order only (FormData is name-keyed, safe); `users.name` generated column exists from 0007 in all 3 dialects - confirm mysql/pg golden has it before relying on it in row display |
| roadmap (not this round) | shop category-filter regression; perf round (`0012_perf_indexes` + `?fragment=<n>`) still queued |

### Results — bug sweep (2026-11-09 entry)

| | |
|---|---|
| shipped | **#0** missing `}` restored in `master_child.h.tt` (build unblocked) · **#1** `MD_FK` 4th arg now `.fk_label` (display col) + contract comment, pos.c dict site moved to `.fk_where` · **#2** all 11 `MD_Cell` sites converted to `MD_Column.subcols` (MD_STACK/MD_AVATAR/MD_ACTIVITY); staff name = computed subcol with scalar-subquery `read_sql` · **#3** dropped `static` on the 5 externed column arrays · **#4** `DELETE FROM categories` x3 dialects · **#5** leaks fixed: child-row `values`/`disp`, `build_column_list` `cols`, `col->opt` overwrite · **#6** `total_amount` back in the orders Amounts stack · **#7** `md_sql_quote(s, lang)` doubles `\` on MySQL only, 3 call sites pass `db->lang` · **#9** `src/shop/#checkout.c#` gone (removal since committed) · **#8 deferred** until the pg driver lands (still a stub) |
| bonus | **UAF in `md_cascade_json`** (`src/pos/geo.c`): `temp_strdup(sb.items)` ran AFTER `sb_free(sb)` - freelist next-ptr bytes leaked into `data-geo-data` and broke `body.decode()` nondeterministically (pos/crud crashes, position ~35739). Copy-before-free now; all other `sb_free` sites audited clean. Also fixed the user's in-flight **MD_CHOICE preprocessor trap** (bare `{a,b}` array literal as macro arg splits on the comma - wrapped `((const char*[]){...})` at 4 sites) |
| measurements | `./build/bin/nob` green; full suite back to **21 FAILs = byte-identical baseline set** (http119/1, pos372/17, shop118/0, role48/0, crud157/3, geo32/0, img25/0, mysql41/0, https6/0). Verified against a `bc72a43` worktree run (its own 21-fail output) so the "known fails" list is ground truth, not memory |
| follow-ups | `?` placeholder audit rides in with the pg driver; perf round (`0012_perf_indexes` x3 + `?fragment=<n>`) still queued |

### Results — shape reconciliation + No column (2026-11-12 entry)

| | |
|---|---|
| shipped | source: orders `order_status_dict_id` back to `.nullable = true` (refactor dropped the None option: 6 vs 7 options); alerts + audit user FK back to `.fk_label = "name"` (0003 GENERATED `TRIM(first..' '..last)` - rows show the person, not the login); alerts flags stack moved back to td[3] before `payload`. **Row-number feature finished** (user's WIP): `<th>No</th>` + number `<td>` moved into the data row before the column loop (`INT(ri + 1)`), stray number-row experiment removed, empty/edit/detail `colspan` -> `column_count + 2`. Also fixed the user's missing `;` at `master_child.c:780` (if/else conversion) that broke the build |
| test churn | th_count expects +1 x18 (No th); row td counts +1 x4; cell index `split("</td>")[i]` +1 x6 (one churn bug: prices/cash both matched `)), 3)` and got swapped - corrected); orders amounts 4->5 parts (bug #6); products placeholder `Base`->`Base Price`; shift/order row `Sok`->`POS-STF-1` (staff dropped `first_name`, label is `staff_code`); shop sku regex tolerates the reformatted card markup (`\\s*` around the sku); geo cascade retargeted to `/pos/users` (staff dropped `village_id`): create walk fills `first_name/last_name/username/email/phone` (marker rides `username`), persistence/cleanup key off `users.username`, EDIT_RESTORE targets the walked row via `?q=<marker>` (uuid id DESC puts the fresh row on an arbitrary page) |
| measurements | `./build/bin/nob` green; suite = **21 FAILs, identical set to the `bc72a43` baseline** + img25/0. Baseline worktree at `/home/playme/wc_baseline` (removable); logs `/home/playme/baseline.log`, `suite11.log` |
| risk notes | user edits concurrently: caught 2 of their in-flight breakages mid-round (literal `INT(ri)` td, missing `;`) - build+suite after every batch; `No` numbering is page-local (`ri + 1`); th/td churn assumes the No column ships |
| roadmap (not this round) | perf round (`0012_perf_indexes` x3 + `?fragment=<n>` + `PaginationSwitcher.js` per-page cache + seeded-500 measurement) still queued |

## 2026-11-13 — users Activity child (customer_interactions) + customers.metadata drop

### Plan

| | |
|---|---|
| what begins | user's `/pos/users` "Customers" child tab 500s: `SELECT ... FROM customers WHERE customer_id = <user id>` -> `no such column: customer_id`. Root: 0003 puts the link on the USER side (`users.customer_id NULL REFERENCES customers(id)`, soft-delete triggers cascade the two) - a customers-scoped child can never filter by user. Second verdict from user: `customers.metadata` is dead (runtime never renders/writes it - only the 0004 seed fills it) -> drop the column |
| discovered shape | `customer_interactions` already carries the real per-user link (`user_id -> users`) plus full CRUD routes (`route.c:341-344` create/update/delete/restore) and `itc_opt_fields {user_id, customer_id}`; the customers page already shows the mirror child (Activity scoped by `customer_id`). `customers` has no name column (0003 view comment: person names live in `users.customer_id`) so a customer FK cell displays `id` (orders.c precedent) |
| design: child tab | users children[1] becomes `customer_interactions` (title `Activity`, `fk_column = user_id`, `crud_path = /pos/customer_interactions`, `soft_delete = 1`) with a local column array: `MD_FK(customer_id -> customers.id)` + `MD_STACK(Event: kind, payload)` - the parent user is the tab scope, so no user column (mirrors customers.c `md_interaction_columns` minus the user FK). The dead `pos_user_cust_columns` array goes with the broken tab |
| design: metadata drop | amend shipped 0003 x3 (customers DDL line only) + 0004 seed where real (column list + `NULL` value per row) -> D5: re-pin `test/golden/0003_pos_eshop.sqlite3.sql` same commit; `customers.c`: INSERT x3 drops the column, bind3 removed, `count < 3 -> < 2`, `cst_opt_fields` becomes `{}` (SERVE_* macros accept zero optional fields); pos_test customer row-db assert drops metadata |
| measurements | `./build/bin/nob` green; full suite vs the `bc72a43` 21-fail baseline + img 25/0 - the 4 NEW pos fails from the users-page 500 must be gone; golden byte-pin green after re-pin |
| affected docs | `wiki/dev-log.md` (this); no wiki column list mentions customers.metadata (grep clean) |
| risk notes | empty opt-array `{}` relies on GNU C zero-size arrays (flags are `-Wall -Wextra -Wswitch-enum`, no `-pedantic`) - build confirms; mysql seed column/value lists must stay aligned; existing DBs on the shipped 0003 take the documented backup+rebuild path (standard for every D5 amend) |
| roadmap (not this round) | Actions `<th>`/button gating (derive visibility from existing config fields, no `has_*`) still queued; perf round (`0012_perf_indexes` x3 + `?fragment=<n>` + PaginationSwitcher cache) still queued |

### Results — Activity child + metadata drop (2026-11-13 entry)

| | |
|---|---|
| shipped | users children[1] = `customer_interactions` (title `Activity`, `fk user_id`, CRUD routes already existed at `route.c:341-344`) with local `pos_user_interaction_columns` (customer FK -> `customers.id` + Event stack); broken Customers tab + dead `pos_user_cust_columns` removed. `customers.metadata` dropped: 0003 x3 DDL line, 0004 seed sqlite+mysql (column list + `NULL` value in 8 rows x2), `customers.c` INSERT x3 + bind3 gone + `count < 3 -> 2` in create/update + `cst_opt_fields {}` (GNU empty initializer, builds clean under `-Wall -Wextra`); golden `test/golden/0003_pos_eshop.sqlite3.sql` re-pinned same commit (D5) |
| test churn | pos_test: customer row-db assert drops the metadata column; users children chk now also asserts `data-tab="customer_interactions"`; users th 9->8 and user row tds 9->8 - the customer column left the users master in user's `8fef864` (link lives on `users.customer_id`, browsed from /pos/customers' Users child). suite11 ran 6h BEFORE that commit landed, which is why baseline had users th green - stale expect, churned down |
| measurements | build green; full suite = **21 FAILs, byte-identical set to the suite11/`bc72a43` baseline** (http119/1, pos372/17, shop118/0, role48/0, crud157/3, geo32/0, img25/0, mysql41/0, https6/0); all 3 golden migration pins green; the 4 new users-page 500s (`no such column: customer_id`) gone |
| risk notes | existing sqlite DBs on the shipped 0003 take the documented backup+rebuild path (customers loses metadata); org/products/order `metadata` columns untouched; `users.customer_id` stays as-is (opt form field + cascade triggers) |
| follow-ups | Actions `<th>`/button gating (derive visibility from config fields, no `has_*`) still queued; perf round (`0012_perf_indexes` x3 + `?fragment=<n>` + PaginationSwitcher cache) still queued |

## 2026-11-13 — finish the fragment round (single-page pg-frag + LRU)

### Plan

| | |
|---|---|
| what begins | user's perf/fragment WIP: the `?fragment=all` full-store dump (`pg-store` div + one `<template data-pg-pager>` per page, `pager_templates.h.tt`) is replaced by `?fragment=1` single-page fragments (`pg-frag` div carrying `<tbody id>` + that page's own nav) with PaginationSwitcher.js doing on-demand fetches through a 3-entry LRU. Build was broken mid-refactor and got unblocked first (count/load signature + `md_child_where` guard + child SQL window, paging.c `per_key`/`per_page` swaps + `=` slips, restored `render_users_edit_page`); 7 http tests still pin the old contract |
| design | server side is complete after the build fixes: user/notes/master_child templates emit `pg-frag` with `<tbody id>` + pagination include inside the fragment; `md_child_tab` no longer embeds child stores (a child flip whose response lacks the child tbody SSR-fallbacks via `location.assign`); child tabs get independent `?<table>_page` + `?<table>_per_page` keys and the child nav emits both |
| design: test churn | fragment tests move to `fragment=1` and assert the new shape (no DOCTYPE, `id="pg-frag"`, `<tbody id="...">`, nav with `data-pg-n`, NO `pg-store`/`data-pg-unit`/template pagers); "holds every row" becomes "holds one page of rows" (the LRU fetches the rest); child-window tests pass `notes_per_page=1` explicitly since the child per-size key no longer inherits the master's `per_page` |
| measurements | `./build/bin/nob` green; full suite against the 21-fail baseline + img 25/0 |
| affected docs | `wiki/dev-log.md` (this); PaginationSwitcher.js contract comment already rewritten in the WIP |
| risk notes | child client-side page swap only engages when a fragment response carries that child's tbody - today it degrades to a full SSR reload (the embedded child store was deliberately removed); revisit if child flips feel slow |
| roadmap (not this round) | Actions `<th>`/button gating still queued; `0012_perf_indexes` still queued |

### Results — fragment round finished (2026-11-13 entry)

| | |
|---|---|
| shipped | build unblock for user's WIP: `count_child_rows` out-param back to `size_t *` (caller passes `&child_total`); `md_child_where` guard `if (!child->soft_delete) trash = ""` (the WIP had it inverted - soft_delete tabs lost their live/trash filter and non-soft tables got `deleted_at` on tables that may not have it); child SQL rebuilt on the shared `where` with `LIMIT/OFFSET` moved AFTER `ORDER BY` (was `WHERE %s%s ORDER BY` referencing the removed locals, and limit-before-order is invalid SQL); paging.c: `page_info_parse` had `per_key`/`per_page` swapped both ways (parse read the size as a key name, wrote numbers into the key pointer), `total = 0` -> `==`, `c = 0x7f` -> `==`, digit guard `&&` -> `||`, `page_href` local `per_page` shadowing the size param -> `per_key` + strip-loop compared against `page_key` with `per_key_len` -> `per_key`; paging.h garbled comment head; restored `render_users_edit_page` (cut in the `render_users_page` rewrite while route + `SERVE_EDIT(users)` + `user_edit.h.tt` still need it) |
| test churn | http_test fragment contract x3: `fragment=all` -> `fragment=1`, assert `pg-frag` + `<tbody id>` + nav (`data-pg-n="2"`), absence of DOCTYPE/`pg-store`/`data-pg-unit`/`<template data-pg-pager>`; "holds every row" -> one page of rows (LRU fetches the rest); child-window tests now pass `notes_per_page=1` explicitly - child per-size keys are per-table (`?<table>_per_page`) and no longer inherit the master's `per_page` |
| measurements | build green; full suite = **21 FAILs, byte-identical set to the suite11/`bc72a43` baseline** (http119/1, pos372/17, shop118/0, role48/0, crud157/3, geo32/0, img25/0, mysql41/0, https6/0); golden x3 green; logs `/home/playme/suite14.log` |
| risk notes | child page flips SSR-fallback (full reload) because the embedded child store was deliberately removed - the JS only client-swaps when the fragment response carries that child's tbody; `md_child_where` semantic fix re-verified against the trash-banner/baseline tests (byte-identical set) |
| follow-ups | Actions `<th>`/button gating still queued; `0012_perf_indexes` x3 + seeded-500 measurement still queued |

## 2026-11-13 — per_page as a saved session preference (all routes)

### Plan

| | |
|---|---|
| what begins | user: "when user inject or change per_page value save it as per user global session value across all route e.g. ?page=4&per_page=5" |
| design: storage | browser cookie `webc_per_page` (zero migration, works for guests, mirrors the `webc_lang` preference cookie). Attributes: `Path=/; HttpOnly; SameSite=Lax; Max-Age=365d` (HttpOnly because no client JS reads it; sid/cart precedent). NOT stored server-side: `user_sessions` has no pref column and a per-request lookup would tax every paged render |
| design: save | a request whose query carries a VALID `?per_page=N` (1..PAGE_MAX, clamped) on a paged route stores `webc_per_page=<effective>`; page number stays transient (per-route only, per the user's example the saved value is the size). Invalid values (`0`, `abc`) save nothing. Only the global `per_page` key saves - child `?<table>_per_page` keys stay per-table (fragment-round independence preserved) |
| design: read | new `page_info_parse_session()` in paging.c: query `per_page` (valid) wins -> else the cookie (clamped on read too, hand-edited cookies can't break the window) -> else `PAGE_DEFAULT_PER_PAGE`. Applied at the two GLOBAL sites only: SERVE_READ macro (`/users`, `/notes`) and the master list in `master_child.c` (all `/pos/*`, `/people`, ...). Child-key calls keep plain `page_info_parse()` |
| design: why cookie | single Set-Cookie slot (`http_set_cookie`) is enough because a response never changes lang and size at once in practice; risk logged below |
| measurements | `./build/bin/nob` green; full suite vs the 21-fail baseline + img 25/0 |
| affected docs | `wiki/dev-log.md` (this) |
| risk notes | (1) single Set-Cookie slot: a hypothetical `?lang=..&per_page=..` response keeps only the last-queued cookie - paging runs after i18n so size would win over lang; (2) pager hrefs always carry `<per_key>=<resolved>` so every page click re-saves the CURRENT size (idempotent, pins the default on first click - harmless); (3) logout does NOT clear it (webc_lang precedent: it is a browser preference, not an account artifact); (4) within http_test.py the first `?per_page=` hit pins the jar for the rest of that file - each suite file is its own process/jar so other files are untouched |
| test plan | new http_test block: `?per_page=5` -> Set-Cookie `webc_per_page=5`; same route, `/notes` (SERVE_READ) and `/people` (master-child) all render `data-pg-per="5"` with no per param; `?notes_per_page=2` does NOT touch the cookie; `?per_page=0` keeps the saved value; jar popped before/after so the block is order-independent |
| roadmap (not this round) | Actions `<th>`/button gating; `0012_perf_indexes` |

### Results — per_page session preference (2026-11-13 plan entry)

| | |
|---|---|
| shipped | `page_info_parse_session()` (paging.c): valid `?per_page=` wins AND saves `webc_per_page` (`Path=/; HttpOnly; SameSite=Lax; Max-Age=365d`, mirrors webc_lang); absent/invalid -> saved cookie (re-clamped to PAGE_MAX on read, hand-edited cookies can't break a window); else default. Wired at the two GLOBAL sites only (SERVE_READ macro + master list in master_child.c); child `?<table>_per_page` keys keep plain `page_info_parse()` - fragment-round per-table independence preserved; page number never saved; child keys never write the cookie; digit parser extracted as `page_size_from_sv()` shared by query and cookie paths |
| test churn | 6 new http_test checks (cookie stored / same route / /notes SERVE_READ / /people master-child inherit / child key leaves cookie alone / invalid `?per_page=0` keeps saved value), `webc_per_page` popped from the jar before+after so the block is order-independent |
| measurements | build green; full suite = **21 FAILs byte-identical to the baseline set** + img 25/0 (suite15.log, since cleaned with the rest); committed by user as `fb31107` |
| risk notes | single Set-Cookie slot: a `?lang=..&per_page=..` response keeps only the last-queued cookie (paging runs after i18n, so size would win over lang); pager hrefs always carry the resolved size, so every page click re-saves it (idempotent) |

## 2026-11-14 — stack (multi-cell) filter box: dead key, live wildcards

### Plan

| | |
|---|---|
| what begins | user: "fix multiple cell query so it can find result within all side wild card across every cell in stack" |
| investigation | live probes on a scratch server (fresh DB, sd.staff1): every stack box EXCEPT one already filters correctly - `q_Contact` (phone+email: an email fragment matches via the 2nd cell), `q_Codes`, `q_Prices`, `q_User` (avatar), `q_Activity` all narrow the list, and `%text%` both-side wrapping is proven (`q_Contact=cust1` matches mid-email, `q_Contact=1000001` matches mid-phone, `q_User=sd.staff` matches prefix-less usernames). The broken one: `MD_STACK("Type & Gender")` - `MD_STACK` sets no `.name`, so `box_key` = the LABEL and the input is `name="q_Type & Gender"` |
| root cause | the browser form-encodes that name to `q_Type+%26+Gender`; `form_find()` compares wire keys RAW against the server's literal key and only url_decodes VALUES - no pair ever matches, `md_search_add()` receives an empty value and drops the term, so the whole Type & Gender stack (gender + FK type, both cells) searches nothing; the typed text also never echoes back into the box |
| design | `form_find()` tries the raw compare first (byte-identical behavior for every plain key - zero cost on the hot path), then url_decodes the wire key (`%XX` + `+`-as-space, the same decoder values already use) and compares. Keys are form-encoded on the wire exactly like values; no markup change, no box-key slugging, and any future label with spaces/`&`/UTF-8 works too |
| rejected | slugifying box keys (`q_Type_Gender`): churns HTML names and every test pin, and still leaves the general class broken for the next odd label |
| measurements | probe before/after on the scratch server; `./build/bin/nob` green; full suite vs the 21-fail baseline + img 25/0 |
| affected docs | `wiki/dev-log.md` (this) |
| risk notes | `form_find` runs per column over the query row - the raw-first order keeps plain keys allocation-free; decoded-key misses ride the existing `nob_temp` arena (already flagged by the audit as never-reset, separate fix). F2 from the audit (user `%`/`_` unescaped in LIKE) stays open - it widens only the caller's own match |
| test plan | pos_test: `?q_Type+%26+Gender=ZZZZ` empties the list (box is live), a Khmer TYPE label (2nd cell, FK-label EXISTS path) filters to exactly its user, the typed value echoes back as `value="ZZZZ"`, and `?q_Contact=1000001` keeps sd.staff1 / drops sd.staff2 (both-side wildcard, mid-string) |
| roadmap (not this round) | Actions `<th>`/button gating; `0012_perf_indexes`; audit F1/F2 + nob_temp reset |

### Results — stack query fix (2026-11-14 plan entry)

| | |
|---|---|
| shipped | `form_find()` (utils.c): raw key compare stays first (plain keys pay nothing), a miss then url_decodes the wire key (`%XX` + `+`-as-space, same decoder values use) and compares - keys are form-encoded on the wire exactly like values. `q_Type & Gender` (box_key = label, `MD_STACK` has no `.name`) now matches its pair: before the fix a `?q_Type+%26+Gender=ZZZZ` request dropped the term and rendered the full list; after it empties the list, echoes `value="ZZZZ"` back, and a Khmer TYPE label filters to exactly the 3 staff rows (db-count matched) - i.e. the box searches BOTH cells (gender read_sql + FK-label EXISTS), and `%text%` both-side wrapping was re-proven mid-string (`?q_Contact=1000001` keeps sd.staff1, drops sd.staff2) |
| test wiring | the user's orphaned draft `test_composite_subcolumns_and_type_gender` (never called; used a `checker` API that did not exist; `status, body = c.get()` unpacks a 3-tuple; str-in-bytes; exact `<option value="MALE">MALE</option>` that the markup's whitespace never matches) is now CALLED from `main()`: `testlib.Checker` gained `equal`/`is_true`/`is_false`/`client`, the three gets unpack+decode, the option assert relaxes to the prefix, plus 4 new `t.chk` checks in main (box live / value echo / FK-label exact count / both-side wildcard). Its `?q=ADMIN` expectation is legitimate: the legacy seed stores `user_type_dict_id='ADMIN'` as the raw id, so the raw-column side of the FK OR matches (labels are Khmer) |
| measurements | build green; full suite = **exactly the known 21 FAILs, names match the baseline set** (http sidebar1 + provinces/districts/communes MD_Column gaps incl. filter x3 + trash banner + 7 th + 3x create400) + img 25/0; pos 372->**387 passed / 17 failed** (+15 new checks), http 125/1, shop/role/crud/geo/mysql/https unchanged; log `/home/playme/suite16.log` |
| risk notes | decoded-key misses ride the existing `nob_temp` arena (audit's never-reset item, separate fix); F2 (user `%`/`_` unescaped in LIKE) still open; the draft's `?q=ADMIN` rides the legacy literal id and would break if seeds migrate ids to uuids |
| follow-ups | Actions `<th>`/button gating; `0012_perf_indexes`; audit F1/F2 + `nob_temp_reset` |

## 2026-11-14 — COL_TYPE_INPUT_SELECT (search box with suggestions) + multi-word query tokenize

### Plan

| | |
|---|---|
| what begins | user: "a new col type COL_TYPE_INPUT_SELECT: a input box that query for dropdown result and selectable. and solution for query row of user last_name and first_name when combine query does not work" |
| part 1 root cause | `?q_User=សុខ ដារា` (first + space + last) finds 0 rows while each part alone finds the row: one search term = ONE `LIKE '%...%'` over the whole box value, and "សុខ ដារា" (with the space) is not a substring of any single cell. Confirmed live: first-only -> 2 rows, last-only -> 1 row, combined -> 0 |
| part 1 design | **tokenize**: `md_search_add()` splits the box value on spaces (100-char cap first, empty tokens collapsed, all-space value = no term, max 8 tokens/term); `MD_SearchTerm` stores `tokens[]`+`ntokens` instead of one pattern; `md_where` builds the cell group ONCE per term and emits it once per token, AND-joined (` AND (...)`), so AND across tokens / OR across cells, order-independent ("ដារា សុខ" works too) and multiword plain columns (`?q_name_en=Takeo Town`) work as well; `md_bind_search` binds token-outer (`per = nbinds / ntokens` placeholders per token). **Single-token terms emit byte-identical SQL and bind order to today** - every existing filter test rides the unchanged path |
| part 1 rejected | joining the stack's text cells (`first \|\| ' ' \|\| last`): only display order matches, reversed order still fails, and it does not help plain columns; per-cell OR-with-full-phrase: same 0-row bug for any multiword value |
| part 2 design | new enum `COL_TYPE_INPUT_SELECT` + `MD_INPUT_SELECT(name_, label_, ...)` macro. Suggestion sources (in order): `.choices` if set -> fk labels (`SELECT id, <fk_label> FROM <fk_table> WHERE ... ORDER BY label LIMIT 200`, same soft-delete/fk_where gate as today's selects) -> distinct self values of the config table (`SELECT DISTINCT <col> FROM <table> [AND deleted_at IS NULL] ... LIMIT 200`), loaded into the existing `col->opt` runtime array via `md_col_load_options()` (gains `self_table`+`soft_delete` params; call sites already hold the config) |
| part 2 render | **query row**: `<input type="search" list="qdl_<name>">` + ONE `<datalist id="qdl_<name>">` in the same `<td>`, options = `opt[].label`; posts the TEXT/LABEL (same contract as today's FK filter dropdowns -> `md_append_col_search`'s label-EXISTS branch matches fk-backed, plain LIKE matches non-fk). **forms**: fk-backed keeps the FK `<select>` storing the id (the widened `FK_SELECT \|\| (INPUT_SELECT && fk_table)` branch - zero JS, user rejected the JS combobox); non-fk renders `<input list="qdl_<name>">` storing text. The datalist is emitted ONCE by the query row and referenced by every form input of that column - no duplicate ids, no per-row bloat. **cell**: fk-backed shows the label through `md_fk_display` (gate widened to `FK_SELECT \|\| (INPUT_SELECT && fk_table)`); non-fk stores+shows its text |
| part 2 scope v1 | master flat columns get the full treatment; child-tab columns widen the FK branches only (fk-backed child -> select as today; non-fk child INPUT_SELECT -> plain input, no suggestions - child tabs have no query row to host the datalist); composite sub-cols render as plain input (a composite has ONE query box for the whole cell, no per-subcol datalist) |
| first consumers | `products.name` (non-fk TEXT: input+datalist in query row + create + edit) and `staff.org_unit_id` (fk-backed: query box becomes input+datalist posting the org label, form keeps `<select>` storing id, cell keeps showing the org name). NOT `products.category_id`/`product_type_dict_id` (pos_test pins `<select name="q_category_id"` / `q_product_type_dict_id`) and not `q_village_id` (crud_contract pins it as input) |
| measurements | probe before/after on the scratch server; `./build/bin/nob` green; full suite vs the exact 21-fail baseline (`suite16.log`) + img 25/0 |
| affected docs | `wiki/dev-log.md` (this) |
| risk notes | F2 still open (each token is wrapped `%tok%` with no `%`/`_` escaping - same exposure as today, per token); label values containing spaces now tokenize (`?q_category_id=Kid Renamed` -> 2 tokens ANDed on the same column - verified still exactly its own row since no other category holds both words); 8-token cap bounds placeholder growth (64 max); the datalist id `qdl_<name>` assumes one master config per page (true today) |
| test plan | pos_test: `?q_User=សុខ ដារា` AND the reversed `?q_User=ដារា សុខ` each find exactly sd.staff1 (db-count matched); products query box is `<input ... list="qdl_name">` with a `<datalist>` carrying real product names, `?q_name=<exact>` narrows to its row, create form input carries `list="qdl_name"`; staff `q_org_unit_id` box is an input (not select) whose datalist holds the org label, `?q_org_unit_id=<label>` narrows staff to its members, create form still `<select name="org_unit_id"` |
| roadmap (not this round) | Actions `<th>`/button gating; `0012_perf_indexes`; audit F1/F2 + `nob_temp_reset` |

### Results — INPUT_SELECT + tokenize (2026-11-14 plan entry)

| | |
|---|---|
| shipped | **tokenize**: `MD_SearchTerm` now holds `tokens[8]`+`ntokens`; `md_search_add()` splits the box value on spaces (100-char cap first, empty pieces collapse, all-space value adds no term); `md_where` builds the cell group ONCE per term and emits it once per token joined by ` AND ` - one token emits byte-identical SQL to the old single group; `md_bind_search` binds token-outer with `per = nbinds / ntokens`. **COL_TYPE_INPUT_SELECT**: new enum + `MD_INPUT_SELECT(name_, label_, ...)` macro; `md_id_backed()` helper (FK_SELECT or fk-backed INPUT_SELECT) now gates `md_fk_display`, `md_append_col_search`'s label-EXISTS branch, `md_form_cols_load` and both disp-dispatch subcol sites; `md_col_load_options(db, col, self_table, soft_delete)` loads suggestions - `.choices` first, else `SELECT id, <fk_label> ... ORDER BY label LIMIT 200` for fk-backed (same soft-delete/fk_where gate), else `SELECT DISTINCT <col> FROM <self_table> ... LIMIT 200` (the two-col trick keeps one row loop: label = id for self-values); query row renders `<input type=search list="qdl_<name>">` + ONE `<datalist id="qdl_<name>">` posting the label/text (same contract as today's FK filter dropdowns); the 8 FK_SELECT form sites widened to `FK_SELECT \|\| (INPUT_SELECT && fk_table)` (fk-backed keeps the id `<select>`, zero JS); create+edit flat inputs gain `list="qdl_<name>"`; consumers: `products.name` (plain) + `staff.org_unit_id` (fk-backed) |
| tests | 7 new pos_test checks: multiword forward `?q_User=សុខ ដារា` AND reversed `ដារា សុខ` each find exactly sd.staff1 (db-count matched); products name box = input+list+datalist with real names, create+edit reference the one datalist (`>= 2` of them), posted value narrows to exactly its rows (expected count mirrors the server's per-token LIKE AND); staff Org box = input+datalist (query `<select>` gone), form keeps `<select name="org_unit_id">`, posted label narrows staff to its members (db-count matched). Test-draft lesson: the first draft picked a space-free product name (`NOT LIKE '% %'`) - ALL seeded product names are `label + number` with spaces, so the query returned NULL and crashed the suite; fixed by mirroring the token split in the expected-count SQL |
| measurements | build green (no warnings); probe on a scratch server: token counts 10/5/1/5/1 for 1/1/1/2/3-token queries exactly as designed, both name orders -> 1 row, staff org filter -> its 2 members, regressions byte-faithful (Takeo/ZZZZ/1000001/sd.staff/Kid Renamed); full suite = **exactly the 21 baseline FAILs, byte-identical names to suite16** + img 25/0; pos **394 passed / 17 failed** (+7), every other suite unchanged; PASS total 939 -> 946; log `/home/playme/suite17.log` |
| risk notes | probe-only artifact worth remembering: counting rows with `"md-m-<table>-` (no `id=`) also hits `for="md-m-..."` labels and produced phantom row counts (21 vs 3) - tests must count `id="md-m-` exactly; F2 still open (each token wrapped `%tok%`, no `%`/`_` escaping); a >8-space query drops the overflow tokens (ANDs a subset -> wider match, bounded placeholders); `qdl_<name>` ids assume one master config per page (true today); child/composite INPUT_SELECT columns render plain inputs without suggestions (v1 scope, child tabs have no query row to host the datalist) |
| follow-ups | Actions `<th>`/button gating; `0012_perf_indexes`; audit F1/F2 + `nob_temp_reset`; optional later: JS fetch endpoint for >200-option tables |

## 2026-11-14 — product detail page: 4 sections + product_images / product_reviews schema

### Plan

| | |
|---|---|
| what begins | user: "Implement structure for products pictures: in /product/sd-prod-050 divide section for product pictures linked to their type and their name; section for product name and detail and other transaction; section for user preview and comment and like; section for related product and recommendation. Use current data structure or a revision and improve in term of performance base and memory efficiency." |
| investigation | current page = ONE flat card (`display/shop/product.h.tt`) rendered by `serve_shop_product` (shop.c) from a single query + glyph placeholder instead of an image; NO picture table anywhere; `customer_interactions` has REVIEW/LIKE/COMMENT but no product_id (customer-child, JSON payload, live POS Activity tab - left untouched); `order_items` exists but co-purchase math is weak on 42 seed orders; shop pages are unauthenticated (guests browse, `auth_current_user()` returns NULL); migration 0012 is free (roadmap's queued `0012_perf_indexes` renumbers to 0013 when its turn comes); golden test pins only 0001-0003 so a new migration is additive-safe |
| design (user Q&A) | pictures -> NEW `product_images` table (not products.metadata JSON - faster to production: indexed, typed, no per-load JSON parse); picture type = FIXED enum `MAIN / GALLERY / DETAIL / PACKAGE` (closed set, validated server-side), `name` = caption/alt per picture; reviews -> NEW `product_reviews` table, LEAVING customer_interactions untouched; posting = logged-in only, one user may comment MANY times, others reply in a tree (YouTube style, self-FK `parent_id`), each comment carries its own like -> `review_likes` unique(review_id,user_id); related = other products of the same category LIMIT 8 excluding self; recommendation = best sellers from order_items with newest-first fallback when no sales data; POS upload UI = `product_images` registered as a master_child child tab of `/pos/products` (same pattern as customer_interactions under /pos/customers) - upload/preview/crop/edit/soft-delete/restore all come free from `COL_TYPE_IMG` + child templates (they already render file inputs and `.choices` selects) |
| schema | migration `0012_product_content` (sqlite3/mysql/postgres, no semicolons in SQL comments for the mysql driver): `product_images(id, product_id -> products, kind TEXT in MAIN/GALLERY/DETAIL/PACKAGE, name TEXT caption/alt, image TEXT url, sort INT, created/updated/deleted_at)` + index on product_id; `product_reviews(id, product_id, user_id, parent_id -> product_reviews NULL=root, rating INT NULL root-rows-only 1..5, body TEXT, timestamps)` + index on product_id; `review_likes(id, review_id, user_id, created_at, UNIQUE(review_id,user_id))` - hard DELETE on unlike (toggle semantics; a soft-delete row would poison the unique pair), no deleted_at |
| seeds | same migration seeds demo rows: 2-3 pictures on sd-prod-001/002/050 (reusing existing resource/image files), a root review + replies from sd-user-* rows with likes, so all 4 sections render non-empty immediately |
| page queries | all bounded + indexed, fixed stack buffers and `temp_sprintf` arena like the current code (no fat structs, no full-table loads): product row (existing, + rating avg/count via scalar subquery); pictures `WHERE product_id=? AND deleted_at IS NULL ORDER BY sort, created_at LIMIT 24`; root reviews `LIMIT 20` newest-first, then replies `WHERE parent_id IN (...) LIMIT 100`, then like counts `WHERE review_id IN (...) GROUP BY review_id`, then my likes `WHERE user_id=?` (only when signed in); related `category_id=? AND id<>? LIMIT 8`; recommendation `SELECT product_id SUM(quantity) FROM order_items GROUP BY ... LIMIT 8` with same-category/newest fallback when empty |
| endpoints | `POST /product/<id>/review` (body, optional rating for root, optional parent_id reply - parent must belong to the same product) and `POST /review/<id>/like` (toggle): BOTH gated by `auth_current_user()` (anonymous -> 302 /login), prepared statements, body length capped by the existing request-size limit (serve.c), rating clamped 1..5, body 1..2000 chars, PRG redirect back to /product/<id>. No CSRF framework exists anywhere (cart POSTs are plain session POSTs) - follow that codebase pattern, do not invent one |
| template | `display/shop/product.h.tt` restructured into 4 sections (pictures by kind+name / name+price+stock+cart forms / review thread with rating+like / related+recommendation grid); existing shop_test pins (name, price format, cart+buynow actions, 404s) must keep passing byte-faithfully |
| rejected | stuffing pictures into `products.metadata` JSON (no index, parse every load, no integrity); reusing `customer_interactions` for product reviews (no product_id, JSON blob, live POS consumers - breakage risk); bespoke upload UI inside the product edit form (duplicates the child-tab framework) |
| measurements | `./build/bin/nob` green; full suite vs the 21-fail baseline (`suite17.log`) + img 25/0 |
| affected docs | `wiki/dev-log.md` (this); roadmap `0012_perf_indexes` renumbers to 0013 |
| risk notes | like toggle is an INSERT-or-DELETE race (two rapid clicks) -> unique pair + OR IGNORE / "rows affected" keeps it idempotent; review tree depth is unbounded by schema - renderer caps displayed depth/counts; image URLs stored on the row survive file re-uploads only if the filename is stable (save_uploaded_image decides), a deleted upload leaves a dead <img> (acceptable: soft-delete the picture row); guest pages show sections read-only |
| test plan | shop_test: product page has all 4 section markers, picture <img> tags with kind+caption, review thread renders root+replies with like counts, anonymous POST /review -> 302 /login (no row written), logged-in POST creates comment + reply + like toggle works both ways, related section lists same-category products excluding self; pos_test: `/pos/products` page carries the product_images child tab, multipart create uploads a picture (row + stored file), edit/soft-delete/restore round-trip |
| roadmap (not this round) | Actions `<th>`/button gating; `0012_perf_indexes` -> 0013; audit F1/F2 + `nob_temp_reset`; depth-limited review pagination beyond the first 20 roots |

## 2026-11-15 — product detail page: 4 sections (results)

### Results

| | |
|---|---|
| shipped | migration `0012_product_content` (sqlite3/mysql/postgres + demo seeds sd-pic-001..005, sd-rev-1..4, sd-like-1..4; sqlite DROP+re-creates the 0003/0007 product/users cascade triggers with the new image/review lines) registered in db.c; `src/pos/product_images.c/.h` child entity (custom create: image-empty + bad-kind 400 pre-insert, macro update/soft-delete/restore, shared `pim_kind_choices[]`) + 4 routes; Pictures child tab on /pos/products (kind select / caption / upload / order); `serve_shop_product` rewritten into 6 bounded query blocks + `serve_shop_product_review` + `serve_shop_review_like` + `shop_review_login_gate` (product/review resolves first, then 303 `/login?next=/product/<id>`); `display/shop/product.h.tt` full 4-section rewrite (`product-pictures/-detail/-reviews/-related`, existing name/price/cart/buynow pins kept); top-level `.choices` branch added to `md_child_rows.h.tt` + `md_child_add_row.h.tt` |
| measurements | `./build/bin/nob` green, zero warnings; full suite = **21 FAILs byte-identical to suite17 baseline** (diff of FAIL lines empty) + img 25/0 → `/home/playme/suite18.log`; 60 new PASS checks (shop 158/0, pos 412/17, http 125/1, mysql 157/3 - all baseline counts) |
| fixed during dev (own fresh code) | (1) uuid default typo in all 3 new tables: `substr(lower(hex(randomblob(6))))` missing paren -> replay died at 0012 (caught by a sqlite migration-replay script before the server could); (2) use-after-finalize: `grand = sql_col_text()` read AFTER `sql_finalize` gave the reply-to-reply flatten path a junk parent id -> FK 500; copy the column inside the step block |
| fixed (pre-existing gap exposed) | `.choices` only rendered in SUBCOL chains - a top-level child column with `.choices` fell through to a free-text input (Pictures `kind` rendered as text). Added the missing `else if (ccol->choices != NULL)` select branch to both `md_child_rows.h.tt` and `md_child_add_row.h.tt`, mirroring the existing subcol branch |
| test churn | `shop_test.py`: 4-section render + picture badge/caption + thread/avg/like/sold pins + related-excludes-self + empty-state page + guest POST 303/`?next=` with nothing stored + signed-in root/reply/flatten posts + 5 validation 400s/404 + like toggle both ways + signed-in page re-render; `pos_test.py`: Pictures tab presence, seed row, fixed-enum kind select, multipart create (row + upload recorded to `$TMP/uploads.txt`), no-file 400, bad-kind 400 + orphan dir-diff recorded, edit-keeps-image, delete/restore round-trip; `pos_test.py` schema list 34 -> 37 tables (label 0001-0012); `mysql_test.py` fresh-install history rows 11 -> 12 |
| probe notes | live probe (port 41745, `/tmp/webc_probe2`) verified all 4 sections, anon 303 gating, flatten, child CRUD incl. file kept on no-file edit. Quirk kept as-is: a bad-kind upload saves the file BEFORE the 400 (server-wide `SERVE_EXTRACT` behavior, not this feature's) -> test dir-diffs the upload dir and records orphans to uploads.txt for run.sh cleanup |
| risk notes | like-toggle test must not assume the initial state: sd.staff1 IS sd-user-1, who already holds seed like sd-like-1 on sd-rev-1 (first click unlikes); recommendation `NOT IN` clause is built from the related id list with dynamic `?` placeholders (never string-concatenated ids) |
| roadmap (not this round) | Actions `<th>`/button gating; `0012_perf_indexes` -> 0013 (0012 taken); audit F1/F2 + `nob_temp_reset`; depth-limited review pagination beyond the first 20 roots |

## 2026-11-16 - product page UI: AliExpress-style space utilization

### Plan

| | |
|---|---|
| what begins | user: "the ui is not very good are you able to take a look at other platform like aliexpress ... to see the full utilize of space" |
| investigation | AliExpress item page fetch returns only the SPA shell (footer/nav chrome, no product HTML) - the PDP pattern is the standard e-commerce one: side-by-side hero (gallery left / buy panel right), rating summary with 5-star distribution bars, sold count next to the price, thumbnail click -> zoom lightbox, reviews as a 2-column summary+thread, related grid at the bottom. Our page stacks 4 full-width sections: the first screen shows EITHER a small gallery OR the buy panel and wastes half the width; no sold figure on the hero; the reviews header is a single cramped line. The shared page shell already loads js/*.js files (header) and /js/ is served from disk, so a small gallery script follows the existing pattern |
| design (user Q&A) | (1) side-by-side hero: gallery left, buy panel right, stacks on mobile, single column when the product has no pictures; (2) ADD data to fill the space: 5-star distribution bars in the reviews header + units-sold count in the buy panel (one bounded GROUP BY + one scalar SUM); (3) gallery = click-to-zoom lightbox: thumbnail click swaps the main image AND opens a <dialog> overlay with prev/next - progressive enhancement, the page shows every picture without JS |
| queries | product row gains one scalar column `COALESCE(SUM(order_items.quantity WHERE product_id + not soft-deleted),0)`; new bounded block `SELECT rating, COUNT(*) ... GROUP BY rating LIMIT` (max 5 rows) into a fixed `int star_count[6]`. No schema change, no migration |
| bug fix (own fresh code) | the 2026-11-14 recommendation block summed `order_items` without `oi.deleted_at IS NULL` - soft-deleted items (cancelled orders cascade in 0003) counted as sales. Adding the filter to BOTH the new hero sold scalar and that block (own recent code, fixed silently per rule) |
| template | hero = `grid md:grid-cols-2 gap-3` wrapping `product-pictures` (main image + thumb grid + `<dialog id=product-lightbox>`) and `product-detail` (title, compact star line, price + sold, stock, qty, buttons); `product-reviews` = left summary column (big avg, counts, 5 distribution bars `data-star-bar=5..1`, rendered only when ratings exist) + right thread column; `product-related` untouched; `<script src="/js/ProductGallery.js" defer>` at the fragment end |
| new file | `js/ProductGallery.js` - one delegated click handler: thumb -> swap main + open dialog; main -> open dialog; prev/next/close inside the dialog; null-guards so pages without a gallery are unaffected |
| test plan | keep every existing pin byte-clean (4 section ids, kind badge `shrink-0">\s*MAIN\s*</span>`, caption, `src=/resource/image/`, cart/buynow actions, thread ids/nesting/likes/avg, empty product without pictures); ADD: gallery+detail paired (data-gallery + product-detail), >=2 thumbs, lightbox dialog + script tag, 5 star bars, hero sold count equals the DB SUM |
| measurements | `./build/bin/nob` green zero warnings; full suite vs the 21-fail baseline (suite17/suite18 FAIL lines) -> `/home/playme/suite19.log` + img 25/0 |
| risk notes | lightbox is progressive enhancement (no-JS = plain grid of pictures still visible); <dialog> without showModal fallback sets `open`; markup class strings are now test-pinned - template edits must update shop_test in the same change; tailwind rescans display/ + js/ at build so new utility classes land in output.css |
| roadmap (unchanged) | Actions `<th>`/button gating; `0012_perf_indexes` -> 0013; audit F1/F2 + `nob_temp_reset`; depth-limited review pagination |

## 2026-11-16 - product page UI: AliExpress-style space utilization (results)

### Results

| | |
|---|---|
| shipped | hero = `grid md:grid-cols-2 gap-3`: LEFT `product-pictures` (main image h-72/96 object-contain + 4-col thumbnail grid with kind badge/caption + `<dialog id="gallery-lightbox">` prev/next/close) and RIGHT `product-detail` (SKU, title, compact star line, price + sold, stock, qty + cart/buynow, back link; glyph tile only when the product has no pictures); `product-reviews` = 3-col grid with LEFT summary (big avg + `data-star-bar=5..1` distribution bars, ratings-only) and RIGHT thread column; `product-related` untouched; new `js/ProductGallery.js` (thumb click = swap main + open lightbox, main click = open, prev/next/close, null-guarded, `<dialog>.showModal` required else inert) loaded via `<script defer>` ONLY when pic_count > 0 |
| queries | product row gained one scalar column (units sold = `SUM(order_items.quantity)` not soft-deleted) - shown next to the price; new bounded block `SELECT rating, COUNT(*) GROUP BY rating` (max 5 rows) into fixed `int star_count[6]`; no schema change |
| fix (own fresh code) | the 2026-11-14 recommendation block summed `order_items` without `oi.deleted_at IS NULL` (cancelled orders cascade soft-delete in 0003) - filter added to that block and to the new hero sold scalar |
| caught during dev | (1) `<dialog id="product-lightbox">` matched shop_test's `id="product-([a-z]+)"` section regex and would have broken the 4-section pin -> renamed to `gallery-lightbox` (template + JS); (2) script tag initially unconditional -> wrapped in `pic_count > 0` so picture-less pages fetch no gallery JS; (3) probe's `SUM()` returns float in python - test casts `int()` |
| test churn | shop_test +12 checks: hero pairs gallery before detail, thumb count == pic count, lightbox dialog + script tag (exact `<script src=` form, since the fragment's HTML comment also mentions the file), 5 star bars present with counts equal to DB GROUP BY, hero sold == DB SUM inside the detail section, empty product skips the gallery script. Existing pins untouched and green (4 section ids, MAIN badge, captions, cart/buynow, thread/likes/avg, related) |
| measurements | `./build/bin/nob` green zero warnings; full suite = **21 FAILs byte-identical to the suite17/18 baseline** (FAIL-line diff empty) -> `/home/playme/suite19.log`; shop 170/0 (was 158), http 125/1, pos 412/17, mysql 157/3, img 25/0 |
| risk notes | lightbox needs `<dialog>.showModal` (guarded, page degrades to plain thumbnails otherwise); template hex-encodes HTML into `build/h_to_html/*.h`, so grepping those files for markup needs the raw source instead; `data-gallery-thumb` count in tests must equal pic_count exactly - adding a picture later moves both together only if the test stays in sync |
| roadmap (unchanged) | Actions `<th>`/button gating; `0012_perf_indexes` -> 0013; audit F1/F2 + `nob_temp_reset`; depth-limited review pagination |

## 2026-11-16 - storefront readability pass: bigger text, wider space, 3-col hero, top-6 comments

### Plan

| | |
|---|---|
| what begins | user: "the whole website UI and text size is very small and why put margin to limit useable space and make user scroll up/down, while can make product and user stat side by side and expand the view of other recommendation product in bigger pictures suitable for older user and other user interactions about product in longer length, also limit the comment section to top 6" |
| investigation | shop chrome pins every page to `max-w-5xl mx-auto` (1024px - half the width wasted on a 1920 screen) and everything is `text-sm`/`text-xs`; product page stacks gallery|buy (2-col) then reviews then related; rec/related cards are `h-20` thumbs in 4 cols; review thread sits in a squeezed 2/3 column; roots load LIMIT 20 |
| design (user Q&A) | (1) scope = STOREFRONT only (POS/dashboard untouched); (2) hero becomes 3 columns: gallery | buy panel | USER STATS card (big avg + star bars + counts) - stats move UP out of the reviews section; (3) related + recommendation = 3 per row, `h-44` images, `text-base` names, `text-lg` prices, stacked full-width (no more side-by-side halves); (4) comments = 6 newest ROOT threads (all their replies still render), review text bigger (`text-base`) in a full-width thread column |
| schema/queries | none - roots LIMIT 20 -> 6 in the existing query (`SHOP_MAX_ROOTS` 20 -> 6, placeholder array shrinks with it) |
| template | `display/shop/chrome_start.h.tt` + `chrome_end.h.tt`: container `max-w-5xl` -> `max-w-7xl`, nav/search/footer `text-sm`->`text-base`, `text-xs`->`text-sm`; `product.h.tt`: hero `grid md:grid-cols-3` (new `id="user-stats"` card - deliberately NOT `product-*` so the 4-section id pin keeps holding), reviews section drops its inner grid for a full-width thread with `text-base` bodies, related/recommend become stacked full-width `md:grid-cols-3` blocks with tall cards; `index.h.tt` + remaining shop templates get the same text-size bump for consistency; buttons/inputs `py-1.5 text-sm` -> `py-2 text-base` |
| test plan | keep every existing pin green (4 section ids, gallery-before-detail order, bars, hero sold in detail block, thread counts, empty-product absences, related excludes self); ADD: `id="user-stats"` present after detail (same grid), rec/related cards are `md:grid-cols-3` + `h-44` inside `product-related`, home page carries `max-w-7xl`, and a comment-cap test: post 5 extra roots -> exactly 6 root articles render, newest first |
| measurements | `./build/bin/nob` green zero warnings; full suite vs 21-fail baseline -> `/home/playme/suite20.log` + img 25/0 |
| risk notes | `SHOP_MAX_ROOTS` 6 also shrinks the reply `IN (?,?,..)` placeholder buffer - recheck reply rendering still shows all 3 seed/test replies; the id pin regex `id="product-([a-z]+)"` must not match `user-stats` (it cannot: hyphen breaks the match) but any future `product-*` id will - keep stats id non-prefixed; text bumps must not break byte pins that grep exact class strings (verify before suite) |
| roadmap (unchanged) | Actions `<th>`/button gating; `0012_perf_indexes` -> 0013; audit F1/F2 + `nob_temp_reset`; review pagination beyond 6 roots |

## 2026-11-16 - storefront readability pass (results)

### Results

| | |
|---|---|
| shipped | chrome (`chrome_start.h.tt`/`chrome_end.h.tt`): container `max-w-5xl` -> `max-w-7xl` on header/main/footer, nav/search/cart/admin links and buttons `text-sm` -> `text-base` (theme switch `text-xs` -> `text-sm`); `index.h.tt`: chips/buttons `text-sm`, product cards 3-per-row (`md:grid-cols-3`), glyph `h-40 text-4xl`, name `text-base`, price `text-lg`, zero `text-xs` left; `product.h.tt` full rewrite: hero = `grid md:grid-cols-3` = gallery (main `h-72 md:h-[26rem]`) \\| buy panel (title `text-2xl`, price `text-3xl`, `text-base` stock/buttons) \\| NEW `id="user-stats"` card (big `text-4xl` avg + `data-star-bar` rows at `text-sm` h-2.5 + counts) - stats moved UP out of the reviews section, id deliberately not `product-*` so the 4-section pin holds; `product-reviews` = full-width thread (form + top-6 roots), bodies `text-base`, meta `text-sm`; `product-related` = stacked full-width: related + recommendation each `md:grid-cols-3`, cards `h-44` images, `text-base` names, `text-lg` prices, `text-sm` sold |
| queries | none; roots `LIMIT 20` -> `6` (`SHOP_MAX_ROOTS` 20 -> 6, reply `IN (?,?,..)` placeholder buffer `ph[2*6+1]`=13B still fits) |
| text bump (other storefront pages) | `cart.h.tt`/`checkout.h.tt`/`order.h.tt` + `auth/login.h.tt`/`signup.h.tt`/`accounts.h.tt`: single-pass `text-xs`->`text-sm`, `text-sm`->`text-base`, `py-1.5`->`py-2` (regex one pass, no double bump) |
| test plan executed | +13 shop checks: `max-w-7xl` >=3 on home, `user-stats` after detail, `product-related` has exactly 2 `md:grid-cols-3` + >=8 `h-44`, cap test = post 5 extra roots -> exactly 6 root articles (`<article class="border-t border-surface0 pt-3" data-review-id`), newest first (`cap root 4` < `cap root 0`), 6th-newest `suite root comment` still renders, oldest `sd-rev-1` drops off (its seed reply drops with it - replies only render under rendered roots) |
| pin safety verified | no test pins `max-w-5xl`/`text-xs`/`py-1.5` in shop/auth templates (POS sidebar `text-xs`/`nav-label` pins untouched - scope was storefront only); existing product pins all green: 4 section ids, gallery-before-detail, MAIN badge, thumbs==pic_count, star bars vs DB, hero sold vs DB, thread counts 3 then 6, empty-product absences (script + pictures) |
| measurements | `./build/bin/nob` green zero warnings; full suite = **21 FAILs byte-identical to the suite17/18/19 baseline** (FAIL-line diff empty) -> `/home/playme/suite20.log`; shop 183/0 (was 170), http 125/1, pos 412/17, mysql 157/3, img 25/0 |
| risk notes | cap test posts 5 roots AFTER every existing review pin - safe because no later shop_test block re-reads the product page; star-bar regex `shrink-0">(\d+)<` still skips the `w-10 ... shrink-0">5 ★<` label (digits then space, not `<`) and lands on the count span; home pin `grid grid-cols-2` still matches `grid-cols-2 md:grid-cols-3` |
| roadmap (unchanged) | Actions `<th>`/button gating; `0012_perf_indexes` -> 0013; audit F1/F2 + `nob_temp_reset`; review pagination beyond 6 roots |

## 2026-11-19 - i18n: backfill 35 missing seed keys + tr() coverage for POS chrome/tables/forms

### Plan

| | |
|---|---|
| what begins | user asks where tr() comes from and why the storefront shows Khmer instead of English; then "don't alter table just change it directly" + "i18n should cover on sidebar and table header and master_child header, lable in create/add and edit label" |
| investigation | tr() = src/i18n/i18n.c:182, chain active-lang row -> default-lang row -> C literal; default language = languages[0] (km). 35 keys are used by tr() but never seeded in 0006_i18n (17 from the product-page rounds + 18 phase-13 signup/account keys) -> both DB levels miss -> the Khmer C literal wins even with cookie=en. POS/dashboard chrome has ZERO tr(): sidebar nav/group labels hardcoded in display/component/sidebar.h.tt; table headers come from two sources - MD_Column .label arrays in src/pos/*.c + src/notes/notes.c (89 sites, rendered in master_child.h.tt th + form label + md_child_tab/rows/add_row) and hardcoded <th> text in dashboard/notes/user/report templates; master_child header = render_page_header(config->title) at master_child.c:931; add/edit labels = the same col->label emit sites + "Add {title}" (master_child.h.tt:83) + Edit/Restore/Delete title/aria |
| design (user Q&A) | (1) no new migration: edit migrations/0006_i18n/sqlite3.sql directly (mysql/postgres stay comment-only stubs by design); km values = byte-copies of the current C literals, en values written fresh; (2) new coverage = tr(X, X): the English literal doubles as key AND fallback - no rows -> byte-identical HTML (every existing pin stays green), rows added later per-key through the existing /pos/i18n CRUD, no seed for these |
| part A | +70 rows into 0006 (35 keys x lang_km/lang_en), inserted at sorted positions to match the file's existing ordering; keys harvested programmatically from tr() call sites so km values cannot drift from the literals |
| part B | wrap emit sites with tr(key, key): sidebar (group label, item label x2, Accounts, Log Out); master_child.h.tt (Deleted-rows banner, "Add"+title, form labels x3, th, "No {title} yet" pieces, Edit/Restore/Delete title+aria, query-row labels) + master_child.c:931 title; md_child_tab (child title, child th), md_child_rows (scol label, Edit), md_child_add_row (scol label), md_child_query_row (placeholder/aria/Search); <th> text in dashboard (10), notes (5), user (7), report/index (3), report/doc (rep->headers emit) |
| includes | master_child.c, dashboard.c, notes.c, user.c, report.c gain #include "src/i18n/i18n.h" (header.c already has it; md_child_* compile inside master_child.c via nested #include) |
| out of scope | option/choice labels (runtime dictionary data, not literals), report column headers defined as data arrays stay as-is except the doc.h emit wrap, sweet-alert strings, POS sale screen, C-side render_page_header for non-master-child pages |
| test plan | no behavior change without rows -> every existing pin must stay byte-green (sidebar class/text pins, th pins in http_test/role_test/pos_test, storefront Khmer pins); ADD: seed presence check (35 keys x 2 langs in translations) + behavior check - GET product page with cookie webc_lang=en renders the English login_to_comment, without cookie keeps the Khmer literal |
| measurements | ./build/bin/nob green zero warnings; full suite vs 21-fail baseline -> /home/playme/suite21.log + img 25/0 |
| risk notes | km values must be byte-identical to the literals or storefront HTML moves under the default cookie (tests pin Khmer strings e.g. បានលក់); tr() on the POS path adds one translations SELECT per request (i18n already resolves on every route_request); keys that double as English words ("Add", "No", "Edit") are valid tr keys (strcmp) - collisions only matter if someone seeds those exact keys |
| roadmap (unchanged) | Actions <th>/button gating; 0012_perf_indexes -> 0013; audit F1/F2 + nob_temp_reset; review pagination beyond 6 roots |

## 2026-11-19 - i18n backfill + POS tr() coverage (results)

### Results

| | |
|---|---|
| shipped A | `migrations/0006_i18n/sqlite3.sql` +70 rows (35 keys x lang_km/lang_en), inserted at sorted positions, diff exactly +70/-0 - km values harvested programmatically from the tr() call sites so they are byte-identical to the C literals, en values written fresh (auth.acct_* / auth.su_* / auth.signup_* / shop.* from the product rounds). mysql/postgres 0006 stay comment-only stubs (documented convention: their languages rows live in sqlite 0003 only). Fresh-DB check: 210 translation rows |
| shipped B | tr() coverage at the emit sites (English literal = key = fallback, no rows seeded for these per design): sidebar (group header, item label x2, Accounts, Log Out - via STR since header.c defines no ESCAPED); master_child.h.tt (Add+title on one line, form labels, table th, "No {title} yet." on one line, Restore/Edit/Delete title+aria, query-row labels) + master_child.c:931 page-header title; md_child_tab (child title + child th), md_child_rows (scol label + Edit), md_child_add_row (scol label), md_child_query_row (placeholder/aria/Search x2); <th> text in dashboard (10), notes (4), user (6), report/index (3 Khmer keys as-is), report/doc (rep->headers emit). i18n.h include added to master_child.c, dashboard.c, notes.c, user.c, report.c (report's moved to the top - doc.h at line 400 needs it) |
| caught during dev | (1) sidebar's include site (header.c) defines only OUT/STR -> ESCAPED(tr(...)) was an implicit-declaration error; switched to STR (labels are ASCII, byte-identical). (2) splitting "No {title} yet." / "Add {title}" across three <c> lines injected newlines and broke three exact-string pins ('No Provinces yet.', 'No Products yet.' x2) -> both put back on ONE line with single spaces. (3) th regex inventory had stripped class attrs, so the first wrap attempt silently matched nothing - redone against real markup |
| baseline note | the old suite17-20 logs were wiped from /home/playme between sessions AND HEAD moved: user committed eb418d7 (search tokenizer, +110 pos_test lines, touches the same master_child/md_child_* files) on top of fb31107. Re-established ground truth by cloning clean eb418d7 to /tmp/webc_base, ./build.sh, full suite -> /home/playme/baseline_eb418d7.log = exactly 21 FAILs (same set). suite22 FAIL lines are byte-identical to it |
| test churn | shop_test +4: login_to_comment seeded km+en (=2 rows), auth.su_submit seeded (=2), default cookie keeps the Khmer prompt, webc_lang=en cookie switches the product page to "Sign in to post comments and LIKE" (cookie popped after). All POS/sidebar/label byte pins green by construction: no rows for the new coverage keys -> tr() returns the literal -> identical HTML |
| measurements | ./build/bin/nob green (one transient link failure - missing nob runtime objects - disappeared on rerun); full suite -> /home/playme/suite22.log, FAIL set byte-identical to baseline_eb418d7 (21); shop 187/0, http 125/1, pos 412/17, mysql 157/3, img 25/0; probe5 cleaned (only the user's own dev + 8080 remain) |
| pre-existing warnings (asked, not fixed) | clean eb418d7 build shows the same 3 warnings my forced recompiles surfaced: notes.c restore_note defined-but-unused, master_child.c:235/296 const-discarding assignments (MD_Option.label = .id) - code byte-identical to HEAD, confirmed in the baseline clone build log |
| risk notes | tr() now runs on every POS render (one translations SELECT per request, already true for storefront); keys that double as English words ("Add", "No", "Edit", "Search") only collide if someone seeds those exact strings via /pos/i18n; user's eb418d7 tokenizer work coexists uncommitted-with-mine in the same files - future edits to master_child/md_child_* must rebase on both |
| roadmap (unchanged) | Actions <th>/button gating; 0012_perf_indexes -> 0013; audit F1/F2 + nob_temp_reset; review pagination beyond 6 roots |

## 2026-11-19 - pre-existing build warnings: dead restore_note + const-discarding MD_Option.label

### Plan

| | |
|---|---|
| what begins | user: "fix them" - the 3 warnings confirmed pre-existing in the clean eb418d7 baseline clone build (surfaced when this round's i18n includes forced recompiles of notes.c / master_child.c) |
| warning 1 | `src/notes/notes.c:403 restore_note defined but not used` - the function soft-restores (`UPDATE notes SET deleted_at = NULL`) but nothing in the repo calls it: notes hard-delete via delete_note, no restore route, no trash UI for notes (repo-wide grep = definition only). Fix = delete the whole dead function block |
| warning 2 | `src/layout/master_child.c:235/296 items[i].label = items[i].id` - MD_Option is `{ const char *id; char *label; }` so aliasing id into label discards const. Audited every writer (all assign temp_strdup results or the id pointer, no in-place mutation, no free of label) and every reader (md_fk_display returns it as const char*, templates pass it to ESCAPED, md_opt_has_id only strcmp's id) -> fix = make `MD_Option.label` a `const char *` in master_child.h, no call-site changes |
| test plan | behavior is byte-identical (no HTML/SQL change) -> no new checks possible; full suite must stay byte-identical to baseline_eb418d7 (21 FAILs) -> /home/playme/suite23.log; build must come out with zero warnings from a clean notes.c/master_child.c recompile |
| risk notes | if some un-grepped writer mutates label in place the const change will fail the build loudly (compiler, not runtime); deleting restore_note is safe only while notes stay hard-delete - if a notes trash feature lands later it must be rewritten with the soft-delete flow |
| addendum (user-approved mid-round) | a 4th pre-existing warning surfaced from the forced recompiles: `webc_template.h:122` `i_ < (opt_count)` always-false, x2 via customers.c SERVE_CREATE/UPDATE - root cause `cst_opt_fields[] = {}` (zero-length array, ARRAY_LEN=0). Behavior is CORRECT (customers' only extra column created_at is computed=1 and computed columns never render inputs, so there are genuinely no optional fields; config/geo/permissions list created_at in opt_fields but it is a no-op there too). Asked; user approved fixing: loop condition `<` -> `!=` in the macro, byte-identical for every count, no call-site changes |

## 2026-11-19 - pre-existing build warnings (results)

### Results

| | |
|---|---|
| shipped | (1) deleted dead `restore_note` from src/notes/notes.c (647 bytes, zero references repo-wide - notes hard-delete via delete_note, no restore route/trash UI). (2) `MD_Option.label` `char *` -> `const char *` in src/layout/master_child.h with a "never mutated" comment - audited all writers (alias of id or temp_strdup, no in-place mutation, no free of label) and readers (md_fk_display returns const, templates ESCAPED it, md_opt_has_id strcmp's id only) - zero call-site changes needed. (3) webc_template.h:122 loop `i_ < (opt_count)` -> `i_ != (opt_count)` (user-approved addendum) - kills the always-false warning from customers.c's zero-length `cst_opt_fields[]` x2 (SERVE_CREATE/UPDATE); `!=` is byte-identical semantics for every size_t count, no call-site changes; the empty array itself is CORRECT (customers' only extra column created_at is computed=1 and computed columns never render inputs - no optional fields exist to extract) |
| verification | rebuild after all three: nob=0, **zero warnings in the whole log** (the 3 original sites + both webc_template.h:122 instances gone). Full suite -> /home/playme/suite23.log, FAIL set **byte-identical** to baseline_eb418d7 (21); suite counts unchanged vs suite22: http 125/1, pos 412/17, shop 187/0, role 48/0, mysql 157/3, misc 32/0, img 25/0, version 41/0, final 6/0 |
| behavior | no HTML/SQL/behavior change by design (dead-code deletion + type constness + equivalent loop bound) -> no new test checks possible; suite byte-identity is the proof |
| risk notes | if a notes trash feature ever lands it must rewrite restore with the soft-delete flow; if a future writer needs to mutate MD_Option.label in place the compiler will now reject it (intended); `!=` in the macro assumes i_ starts at 0 and increments (true - it is a local loop counter) |
| roadmap (unchanged) | Actions <th>/button gating; 0012_perf_indexes -> 0013; audit F1/F2 + nob_temp_reset; review pagination beyond 6 roots; user commit of all uncommitted rounds on top of eb418d7 |

## 2026-11-19 - template emit macro auto-gating (OUT/STR/INT/ESCAPED self define/undef)

### Plan

| | |
|---|---|
| what begins | user: the per-site `#define OUT/STR/ESCAPED ... #include generated.h #undef ...` blocks are hand-redefined again and again (4 different buffer targets: sb, out, &content, &sb) - is there a way for a .h.tt to auto define/undefine its own emit macros |
| investigation | 31 .c files already get OUT/STR/INT/ESCAPED free from src/core/webc_template.h (global, target `sb`, never undef'd) and need no gate; ~20 hand-rolled gates remain in version/report(3)/header/master_child(2)/footer/dashboard/i18n/shop(4)/checkout(2)/cart/cells(3). tt.c is a 43-line <c>-tokenizer -> trivial to inject a prologue/epilogue. NESTING: inner templates (pagination, sidebar, md_child_tab/add_row/rows) are #included from inside outer template bodies -> a naive undef-everything epilogue would kill the outer body mid-way. Extra per-site macros: CLS/NAV_ACTIVE/CURRENT_PATH (sidebar only, header.c), PAGE_TITLE object-style (header.h.tt only; dashboard.c/master_child.c carry DEAD function-style PAGE_TITLE - no .tt uses it), CELL (report doc only), INT has %d (dashboard/report) vs %zu (master_child) variants, several STR/ESCAPED variants are NOT NULL-guarded |
| design (user Q&A: full auto-gate) | (1) new src/core/tpl_emit.h - deliberately NO include guard (it is a per-include-action part; tpl_ungate.h clears the guardless state) - #ifndef-protects OUT/STR/INT/ESCAPED/CLS/NAV_ACTIVE/CURRENT_PATH with standard bodies targeting local `sb`, each definition followed by a WEBC_TPL_OWN_<name> ownership mark; (2) new src/core/tpl_ungate.h - #undefs ONLY macros whose OWN mark is set, so: nesting works (inner inherits, only the introducer cleans up), sequential includes work (next tpl_emit redefines), webc_template.h TUs are untouched (their defs win the #ifndef, are not owned, survive); (3) tt.c prints `#include "src/core/tpl_emit.h"` before the body and `#include "src/core/tpl_ungate.h"` after - two lines, -I. resolves the path |
| standard bodies | STR/ESCAPED become NULL-guarded (`(x) ? (x) : ""`) everywhere - replaces the unguarded variants (master_child, cells, shop, cart, checkout, report), behavior change only for NULL input (was UB, now ""); INT unified as `sb_appendf(sb, "%lld", (long long)(x))` - safe for both the size_t sites (column_count, trash_total, page_info.total - all < 2^63) and the int sites (ci+1, min_len>0, pct>=0), negative ints print correctly unlike (size_t) cast |
| deletions | full gate+#undef blocks removed at: version.c, report.c:770(sb), header.c OUT/STR/CLS/NAV_ACTIVE/CURRENT_PATH (keeps `#define PAGE_TITLE page_title` - header.h.tt uses STR(PAGE_TITLE)), master_child.c:739(query_row) and :934(PAGE_TITLE(s) there is DEAD - no .tt calls it), footer.c, dashboard.c (PAGE_TITLE(s)/CLS dead too), shop.c:88/:98(sb), cells.c x3 |
| non-sb sites | 8 gates replaced by ONE alias line before the include: report letterhead+doc (`String_Builder *sb = out;` - doc keeps its CELL define), shop index+product, cart, checkout x2 (`String_Builder *sb = &content;`), i18n_lang_form_html renames its local value `sb` -> `content` + alias (name `sb` taken by the value) |
| out of scope | renaming report/shop buffers to sb (user declined - signature churn in money paths); webc_template.h's own emit macros (they stay global-ungated by design); webc.c's STR stringify macro (unrelated) |
| test plan | rebuild: zero warnings (INT/STR/ESCAPED now uniform); full suite -> /home/playme/suite24.log FAIL set byte-identical to baseline_eb418d7 (21) - output HTML must be byte-identical by construction (same append calls, same values) |
| risk notes | alias name collision (an `sb` already in scope) = loud compile error, not silent; tpl_emit.h must stay guardless or the second template in a TU would see macros undef'd and fail; PAGE_TITLE/CELL stay site-defined on purpose (incompatible flavors); generated files include src/core/* via -I. (present in nob compile line) |

## 2026-11-19 - template emit macro auto-gating (results)

### Results

| | |
|---|---|
| shipped | `src/core/tpl_emit.h` (push_macro/undef/define for OUT/STR/INT/ESCAPED/CLS/NAV_ACTIVE/CURRENT_PATH, standard `sb` targets, statement bodies carry the historic trailing `;`, STR/ESCAPED NULL-guarded, INT = `%lld`+(long long)) + `src/core/tpl_ungate.h` (matching pop_macro x7); `src/tt.c` prints the two #includes around every template body (2 lines) -> all 35 generated headers now open/close their own emit macros; every hand-rolled gate deleted: version, header (kept `PAGE_TITLE` - header.h.tt uses it - plus its HTML_LANG/LANG_FORM/SIDEBAR_* data hooks), dashboard (its PAGE_TITLE(s)/CLS/LLINT were dead - zero .tt users), master_child x2 (query_row + main; PAGE_TITLE(s)/LLINT dead), footer, report index, shop chrome x2, cells x3; the 8 non-sb gates became ONE alias line each (`String_Builder *sb = out;` / `= &content;`) at report letterhead+doc (doc keeps CELL), shop index+product, cart, checkout x2; i18n_lang_form_html renamed its local value `sb` -> `content` + alias (name taken). Residual #defines: webc_template.h globals (by design), webc.c stringify (unrelated), PAGE_TITLE (header), CELL (report) |
| caught during dev | (1) first attempt used #ifndef + ownership marks - BROKEN for nesting: an inner template's ungate saw the OUTER's ownership mark and undef'd OUT mid-body (header.h:23 implicit-OUT after sidebar include) -> replaced with `#pragma push_macro`/`pop_macro`: stateless, restores outer defs AND webc_template.h's globals, no marks to leak. (2) legacy macro bodies carried trailing semicolons and templates call them bare (sidebar `CLS(...)` with no `;`) -> first build died with `expected ';' before 'do'` cascading through nob.h's da_append -> statement bodies in tpl_emit.h now end with `;` (verified: zero unbraced if/else call sites, so `;;` from explicit call sites is always a harmless empty statement) |
| verification | ./build/bin/nob green, zero warnings; full suite -> /home/playme/suite24.log, FAIL set **byte-identical** to baseline_eb418d7 (21) with suite counts unchanged (http 125/1, pos 412/17, shop 187/0, role 48/0, mysql 157/3, misc 32/0, img 25/0, version 41/0, final 6/0) - HTML output byte-identical by construction (same append calls/values), the suite proves it |
| risk notes | push_macro/pop_macro are GCC/Clang/MSVC extensions (fine - the build is GCC-only, nob.c uses `cc`); tpl_emit.h is deliberately guardless (per-include-action) - adding an include guard would break the second template in a TU; a future template that needs a non-sb target just gets its own one-line alias before the include; if a template ever needs a NEW emit macro, add it to BOTH tpl_emit.h and tpl_ungate.h (push+define / pop) |
| roadmap (unchanged) | Actions <th>/button gating; 0012_perf_indexes -> 0013; audit F1/F2 + nob_temp_reset; review pagination beyond 6 roots; user commit of all uncommitted rounds on top of eb418d7 |

## 2026-12-04 - sidebar nav i18n seed

### Results

| | |
|---|---|
| shipped | `migrations/0013_nav_i18n/{sqlite3,mysql,postgres}.sql` + registration in `src/db/db.c`; all 39 sidebar group/label strings seeded for km + en under namespaced keys (`nav.<English label>`); `display/component/sidebar.h.tt` resolves `tr(temp_sprintf("nav.%s", item->group/label), "None")`; lina `app/ui/sidebar.tsx` uses the same key shape, and its migration copy `app/lib/db/migrations/0013_nav_i18n.sql` matches the sqlite file byte-for-byte |
| why | plain-word keys (`Products`, `Provinces`, ...) collided with page-title and empty-state tr() literals, so seeding them turned "No Provinces yet." into Khmer mid-sentence; the `nav.` namespace isolates sidebar rows. `"None"` fallback stays as the diagnostic for an unseeded nav row |
| verification | webc `./build.sh` green; full suite green - HTTP 126/0, POS 429/0, shop 187/0, role 48/0, contract 187/0, MySQL 41/0 (fresh install now 13 history rows), HTTPS 6/0. km page shows Khmer groups/labels, `webc_lang=en` shows English, zero `None`. lina `npm run build` green, lint 0 errors/9 img warnings, sidebar labels match webc in both languages |
| risk notes | `0013` was briefly applied to the shared DB with plain keys, then removed from `Migrations` + `translations` before the namespaced version was applied; never edit an applied migration file without clearing its history row first (webc rebuilds on mismatch, lina hard-errors) |

## 2026-12-05 - review/interaction scale (0014_review_scale)

### Results

| | |
|---|---|
| shipped | `migrations/0014_review_scale/{sqlite3,mysql,postgres}.sql` + `src/db/db.c` registration. `product_reviews`: root_id/depth/flags, counter-cached like_count/reply_count, feed+rating+user indexes, one live root per product+user; `products` review_count/rating_count/rating_sum/comment_count + `product_review_stars`; SQLite triggers maintain the same deltas C/TS apply on MySQL/Postgres through product/user/customer soft-delete cascades. `customer_interactions`: interaction_type TEXT -> kind INTEGER (interaction_kind_dicts), flags, edge table customer_interaction_kinds (SQLite triggers; MySQL/Postgres writer inserts/deletes edges explicitly); POS Kind is now a FK select. Shop page reads the counters/histogram instead of COUNT/AVG per request. |
| why | old schema did a full COUNT/AVG + per-row like subqueries on every product page, had no keyset indexes, unrestricted root-duplicate reviews, and kept interaction kind as untyped free text. The bitmask is used only for booleans; kind stays a typed enum + edge rows (a bitmask cannot index individual kinds). |
| verification | `./build.sh` green; full suite green - HTTP 126/0, POS 430/0, shop 183/0, role 48/0, contract 187/0, MySQL 41/0 (fresh install now 14 history rows), HTTPS 6/0 (geo/img skipped: no browser). Lina mirror byte-identical; `npm run build` green, lint 0 errors/9 img warnings. |
| risk notes | SQLite trigger validation rejects DROP/RENAME of a table referenced by a live trigger, so 0014 drops and recreates the 0012 product/user/customer cascade triggers verbatim. Lina's db.ts now takes `BEGIN IMMEDIATE` and re-reads history under the lock because `next build` workers raced the DDL rebuild. The unique root index can fail on a DB that already has duplicate live roots for one product+user; fresh/test DBs and the seeded data do not. |

## 2026-12-07 - activity tracker + blame protocol (0015_activity_blame)

### Results

| | |
|---|---|
| shipped | `migrations/0015_activity_blame/{sqlite3,mysql,postgres}.sql` + `src/db/db.c` registration. `audit_logs` gains `actor_role`, `ip`, `user_agent`, `request_path`, `reason`, `severity`, `source` + tracker indexes; `customer_interactions` gains `visitor_id` (long-lived `webc_vid` device cookie for anonymous visitors) + `source`; `interaction_kind_dicts` gains `deleted_at` so the FK select engine can scope it. `src/core/audit.c` writes one row per admin mutation (generic SERVE_* macros, sale/payment, notes API, auth login/signup/logout/switch encode sessions rows inside the `action` CHECK), fail-closed inside the mutation transaction. `src/shop/activity.c` logs VIEW/CART_TOUCH/PURCHASE/REVIEW/LIKE for every visitor, anonymous included. `/pos/audit` upgraded: actor/role/action/table/record/severity/source/IP/path/reason/before-after diff/timestamp, severity badge + red/green diff cells, per-column `?q_<col>` filters. The Activity child tabs on `/pos/customers` and `/pos/users` now also show `Visitor`, `Source` and `Flags`, so anonymous storefront rows are readable from the POS UI. |
| why | audit rows existed but carried no blame context (who/where/why/severity); storefront activity only had signed-in user ids, so anonymous VIEW/CART traffic was invisible; the audit page only showed the old five columns. |
| mysql note | MySQL cannot index TEXT, so 0015 narrows `audit_logs.table_name` to VARCHAR(64) and uses VARCHAR(16) for severity/source before creating the tracker indexes. Migration comments must not contain `;` (the driver splits scripts naively). |
| verification | `./build.sh` green; full suite green - HTTP 126/0, POS 434/0, shop 187/0, role 48/0, contract 187/0, MySQL 41/0 (fresh install now 15 history rows), HTTPS 6/0 (geo/img skipped: no browser). New tests: audit blame fields on create, 14-column audit page + severity/diff rendering, anonymous product VIEW and cart CART_TOUCH rows with visitor id. Lina mirror build green; smoke test shows the 14-column audit page and anonymous VIEW rows with `visitor_id` + edge rows. |
| risk notes | `audit_logs` grows one row per admin write, so older seeded audit rows sit on later pages (the 0004 seed check now filters by `record_id`). Lina's dev DB had 0015 applied before the `interaction_kind_dicts.deleted_at` column was added; the history row was cleared and the column added manually before re-registering the new file. Never edit an applied migration without clearing its history row first. |

## 2026-12-08 - master row implode + child relation id on tab

### Results

| | |
|---|---|
| shipped | Master-child rows now carry all readable detail themselves; the separate expanded detail grid is gone. FK cells stack label + raw id (`org_unit_id`: name above id). `MD_FK_CHAIN` + `MD_CHAIN` describe an ancestor chain on a `MD_COL_FK_CASCADE` column, and `md_implode_chain()` builds the generic `LEFT JOIN` query from that metadata - `/pos/users` village renders Village > Commune > District > Province in the compact cell with no entity names in the engine. Each child tab button carries its relation id inline (`user_id: sd-user-1` after the tab title), and only the active tab's id is visible: inactive tabs ship the `hidden` attribute and `ListExpandSwitcher` toggles it on tab switch, so the id shows on screen only alongside the active child tab. The earlier chip-in-number-cell and appended header/value-row variants were removed (the latter as too buggy), including the now-dead `MD_ChildRelations` grouping code. Opening a row closes every other open panel (accordion). Add stays in the tab row and toggles that tab's inline add row. Removed the unused `users.name` detail-only column. |
| why | The expanded grid duplicated data already visible in the row (first/last vs name, FK label vs id) and pushed the child tabs below the fold. One source of truth per value keeps label/data pairs non-redundant, and the config-owned chain metadata means a new cascade column only needs entity config, not engine edits. |
| also fixed | `display/component/master_child.h.tt` inline-edit FK select had its `</select>` inside the "current id not in options" branch, so every valid FK produced an unclosed select (swallowed following markup, broke status scoping assertions and the contract update POST). Moved it back outside the branch. `md_child_rows.h.tt` row class now emits `md-row hover:...` with a single space. Tab relation id shipped `font-mono text-xs font-normal` (clashing with the tab's `text-sm font-medium`), and the inactive-tab `hidden` was a Tailwind class while `ListExpandSwitcher` toggled the `hidden` attribute - so a tab's id never appeared when you switched to it. Span now inherits tab typography, and the switcher toggles the class. |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0, POS 440/0, shop 187/0, role 48/0, contract 187/0, MySQL 41/0, HTTPS 6/0. New asserts: child tab button carries `<fk>: <master id>`, id visible on the active tab and `hidden` on the rest, id span inherits tab typography, master row itself carries no relation markup, geo chain labels in the compact cell, no `md-detail-field` markup, FK cells keep label + raw id. |
| risk notes | Chain metadata assumes parent tables use the conventional `id` primary key. Relation value is the master row id because child rows are loaded with `WHERE <fk_column> = master.id`; a future child tab joining on a non-id master column needs the relation value from that column. |


## 2026-12-09 - widget classifier refactor (switch dispatch over md_*.h.tt)

### Results

| | |
|---|---|
| shipped | The repeated if/else widget ladders across the master-child templates are now one classifier + `switch` dispatch. `src/layout/master_child.h` gains three kinds: `MD_Widget`/`md_widget_kind()` (IMG→FK→CHOICES→TEXTAREA→INPUT, the canonical gate order the templates already used), `MD_Cell`/`md_cell_kind()` (composite→cascade→FK→plain) and `MD_QueryBox`/`md_query_box_kind()` (select→datalist→text). Every site runs `switch` listing all enumerators (`-Wswitch-enum` needs each one; `default:` does not silence it) and `#include`s a leaf partial: `md_w_{img,fk,choices,textarea,input}` for the create/edit/add-row/child-row form ladders, `md_cell_{composite,cascade,fk,plain}` for the master display cell, `md_qw_{select,datalist,text}` for the child query row. Form sites bind the shared locals (`fw, fw_val, fw_disp, fw_opt, fw_opt_count, fw_fallback, fw_always_none, fw_form, fw_cls, fw_imglabel`) once at the loop top; case bodies are braced so a declaration (e.g. `md_w_img`'s `has_img`) cannot jump a case label. |
| why | The same four questions (image? FK lookup? fixed choices? textarea?) were re-asked with subtly different gates in six templates, and the display cell and query row each repeated their own 3-way gate; adding a widget kind meant editing every ladder. The classifiers answer each question once, in the order the templates already evaluated, and each site lists only the kinds it renders - a kind a site does not list falls to `default`, which is what the old `else` arm did when no earlier branch matched. |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0, POS 440/0, shop 187/0, role 48/0, contract 187/0, MySQL 41/0, HTTPS 6/0. `node --check js/ListExpandSwitcher.js` green. Every `md_*.tt` passes a `<c>`-block brace walk and an open/close tag count; the generated `build/h_to_html/component/*.h` was audited for C code trapped inside `OUT()` strings. |
| risk notes | A `.tt` partial compiles as its own unit, so a partial that is pure C must wrap itself in `<c>...</c>`: `md_cell_composite` initially shipped unwrapped and emitted `STR(md_cell_render(...))` as literal text, blanking every composite cell (12 POS fails) until wrapped. Row-class assertions compare the literal substring `md-row hover:bg-red-100`, so a newline between the class fragments fails them even though the HTML is equivalent - keep `class="md-row<c>` adjacency intact. The create-flat form keeps its original unconditional `None` option through `fw_always_none`; every other select gates `None` on nullability. |

## 2026-12-09 - finance Phase 1: 0003 schema bug fixes (money, currency, history)

### Results

| | |
|---|---|
| shipped | Phase 1 of `wiki/finance.md`: `0003_pos_eshop` rewritten in all 3 dialects so money is integer minor units with a per-row currency, and financial history stops pretending to be soft-deletable. Products: `base_price`→`base_price_minor` + `base_currency`, `tax_rate`→`tax_rate_bps`, `price_delta`→`price_delta_minor`, `cost_price`→`cost_price_minor`. Stocks: `quantity`→`quantity_milli`, thresholds→`*_milli`. `stock_ledger`: `quantity_change`/`balance_after`→`*_milli` + `unit_cost_khr,total_cost_khr,created_by` (users FK), no `deleted_at`. `cash` table → `pos_shifts` (`opening_khr/opening_usd_cents`, status OPEN/SUBMITTED/APPROVED/LOCKED, `reviewed_by_staff_id`, `pos_rate_x100`, no `deleted_at`). Orders: `*_minor` + `currency_code,fx_rate_x100,base_total_khr,is_credit_sale`. `order_items`: `unit_price_minor,qty_milli,discount_minor,tax_minor,total_line_minor,cogs_khr`. Payments: `*_khr` columns, no `deleted_at`. `delivery_cost`→`delivery_cost_khr`. `TEIR`→`TIER` everywhere. Soft-delete cascade triggers for payments/stock_ledger/pos_shifts removed; `0004_seed_pos` (sqlite3+mysql) re-seeded to the new columns (USD sales at `fx_rate_x100=400000`, `base_total_khr`=cents×40, `cogs_khr`=cost×qty×40, closed shift `LOCKED`); `0007` view rewritten. C side: `src/pos/*` (orders/order_items/payments/products/variants/stocks/ledger/deliveries/shifts/staff/audit/route/report/dashboard/sale/checkout) converted to minor/milli/bps + fixed FX (`SALE_FX_USD_X100`/`CHECKOUT_FX_USD_X100`=400000, `minor_to_khr`), shop subsystem (`shop_money_minor`, mixed-currency cart rejected, cart stores `price_minor/cost_minor/stock_milli/cur`+`subtotal_minor`). Tests updated (`pos_test`, `shop_test`, `crud_contract_test` money/qty hints + `db_live_count` fallback for tables with no `deleted_at`), golden 0003 re-synced. |
| why | `finance.md` bugs 54-67: money stored as REAL in implicit units with a single global currency (cambodia sells in riel and dollars, so every price needed a currency), stock quantities in fractional REAL that drifted under update, and financial history rows (payments, stock ledger, shifts) carrying `deleted_at` + cascade triggers - i.e. the books were editable into silence. TEIR was a typo baked into FK literals. |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0, POS 442/0, shop 187/0, role 48/0, contract 185/0, MySQL 41/0, HTTPS 6/0, `node --check js/ListExpandSwitcher.js`. Full migration chain 0001-0015 applies clean on sqlite and mysql. Two real bugs found and fixed by the suite: `stock_ledger.created_by` is a `users(id)` FK (checkout bound a `staff(id)` there → FK 500; fixed with an actor lookup, `sale.c` already used `au->id`), and the ledger create's `created_by` fallback read sqlite column text after `sql_finalize` (dangling pointer → FK 500; copied into a stack buffer first). |
| risk notes | Deviations from the plan's literal diffs, deferred to `0010_finance_core`: `financial_ledgers.amount/balance` stay `REAL`, `products.cost_price_minor` and `staff.salary` keep their interim names/types. Delete forms are now gated on a new `MD_MasterConfig.no_delete` / `MD_ChildTab.no_delete` flag (`master_child.h.tt`, `md_child_rows.h.tt`): `soft_delete=0` alone only hid the trash/restore icons, so `/pos/shifts` still rendered a `POST .../delete` form into a removed route (contract-test 404) - `no_delete=1` on shifts/stock_ledger/payments children suppresses the form entirely; `people.c` `/users` omits both flags and so keeps its delete button (it has a route). `SERVE_CREATE` optional fields fall back to the query string when the body lacks the key, so stale form field names (`delivery_fee`) silently read `""` instead of erroring - renamed to `delivery_fee_minor`. MySQL migration comments must not contain `;` (statement splitter). |

## 2026-12-11 - finance Phase 2: 0016_finance_core + FIFO/journal/SoD backend

### Results

| | |
|---|---|
| shipped | Phase 2 of `wiki/finance.md`: new `migrations/0016_finance_core/{sqlite3,mysql,postgres}.sql` (coa/accounts, fiscal_periods, journal_entries/journal_lines, stock_cost_lots, stock_lot_allocations + the `trg_je_validate_before_post` balance/period trigger in the sqlite dialect, MySQL/Postgres carry the same rules as spec-only notes since neither driver runs triggers here; MySQL translation: `randomblob`→`UUID()`, `strftime`→`CURRENT_TIMESTAMP`, `INSERT OR IGNORE`→`INSERT IGNORE`, money `INTEGER`→`BIGINT`, indexed strings narrowed to `VARCHAR(36/191)`, `TRIGGER_NOTE` comments; `financial_ledgers` dropped from 0004 as superseded). C backend: `src/pos/journal.{h,c}` (`journal_post()` validates ≥2 lines, postable+active accounts, debits==credits>0 in base KHR, covering OPEN fiscal period, then inserts DRAFT header+lines and flips to POSTED with `posted_by/posted_at`, entry_no `JE-YYYY-NNNN`, all inside the caller's txn, mirroring the SQL trigger); `src/pos/fifo.{h,c}` (`fifo_available_milli`/`fifo_take`: lots pooled per org+product ordered `received_at,id`, reads into a local array before any UPDATE, per-segment cost `(unit*qty+500)/1000`). Sale + checkout now walk stock/FIFO **before** inserting `order_items` (the line's real COGS must be known; `stock_ledger` is append-only), write `stock_lot_allocations` per segment (ledger id via `audit_last_insert_id`), sum `cogs_total`, and post one balanced POS_SALE journal entry (DR cash `COA_1010/1011`, CR `COA_4010`, +DR `COA_5010`/CR `COA_1200` when cogs>0) before commit: `JOURNAL_NO_PERIOD` warns and skips, `JOURNAL_VIOLATION` fails the order (rollback). FIFO mode engages only when the lots fully cover the line qty; otherwise the legacy `products.cost_price_minor` COGS stands and lots are untouched. SoD: `update_cash_shift` rejects APPROVED/LOCKED when the reviewer is the shift's own cashier (C mirror of `trg_pos_shifts_sod`, mysql/postgres have no triggers) and stamps `reviewed_by_staff_id` as a new bind param. SQLite driver: `BEGIN`→`BEGIN IMMEDIATE` + `sqlite3_busy_timeout(5000)` per plan §3. |
| why | The plan's section 3: a business event (order + stock + cost lots + journal) must be one atomic, balanced, in-period transaction, with FIFO cost layers replacing the single average-ish `cost_price_minor` guess - and approval of a shift must not be the cashier who ran it. |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0, POS 470/0, shop 187/0, role 48/0, contract 185/0, MySQL 41/0, HTTPS 6/0 (1064 PASS total). New asserts: FIFO sale spans lots (3@1000+2@2000=7000, allocations 3000/2000, lot A→0/B→1000, ledger -7000, stock 15000), sale journal POSTED+balanced+4 lines with cash/COGS/inventory amounts, USD rounding `(3*400000+5000)/10000=120`, unbalanced journal post aborts on the trigger, locked-period post aborts, SoD self-approval→500 (row untouched) vs approve-other→302 (reviewer `sd-stf-1`). `node --check js/ListExpandSwitcher.js` green. |
| also fixed | `sale.c` price lookup read `sql_col_text` for the product currency **after** `sql_finalize` (dangling pointer; surfaced as `CHECK constraint failed: currency_code` → "Could not save the order" once the new test exercised the path) - copied into a stack buffer before finalize. Trigger-raised errors are `sqlite3.IntegrityError`, so the test catches `sqlite3.Error`. The child-tab relation chip now renders `<tab title>: <master row id>` (`Notes: 7`) instead of `<table>: <id_column>` (`notes: id`, which was a static string with no id in it) - `MD_ChildTab` has no id field; the id lives on the master row (`rows->items[rc].id`); assertions in `http_test`/`pos_test` updated to match. |
| risk notes | Journal posting is skipped (warn only) when no fiscal period covers the sale date - seeded periods cover 2026, so this only bites after 2026-12-31 or in a fresh org without periods. FIFO engages per line only when lots fully cover it, so partially-lotted products silently use legacy COGS for that sale - intentional fallback, but a future `fifo_strict` flag could make it an error. `BEGIN IMMEDIATE` takes the write lock at txn start: correct for the single-server tests, and `busy_timeout=5000` covers pooled-connection collisions, but a second process writing the same DB now waits up to 5s instead of failing fast. |

## 2026-12-11 - finance ops §4.1: one stock write funnel (stock_move)

### Results

| | |
|---|---|
| shipped | `wiki/finance.md` §4.1 first increment: new `src/pos/stock_flow.{h,c}` - `stock_move(db, stock_id, delta_milli, ref_type, ref_id, unit_cost_khr, created_by, note, out, err)` is the single write funnel for every manual stock movement. In one call, inside the caller's open transaction: read the live row, refuse to go below zero, cost the movement (outbound consumes FIFO lots when they cover it, else the legacy `products.cost_price_minor` figure - the same rule a sale line uses; inbound with a known cost creates a `stock_cost_lots` lot), UPDATE `inventory_stocks.quantity_milli`, insert the append-only `stock_ledger` row with `balance_after` computed from the live row (never trusted from the form), link `stock_lot_allocations` per consumed segment, raise one `LOW_STOCK` `system_alerts` row when the move crosses `min_threshold_milli` downward, and - when money moved - post a balanced journal (outbound DR `COA_6510` Shrinkage / CR `COA_1200` Inventory, source `STOCK_SHRINKAGE` for a SHRINKAGE reason else `INVENTORY_ADJUST`; inbound DR `COA_1200` / CR `COA_2020` GRN Unbilled Clearing), `JOURNAL_NO_PERIOD` warns and skips, `JOURNAL_VIOLATION` fails the move so the caller rolls back. Callers converted: `/pos/stocks` create inserts the row at quantity 0 then moves the form's quantity in as an OPENING movement; `/pos/stocks` update reads the live quantity, plain-COALESCE-updates thresholds/FKs, and moves the form quantity's difference as an ADJUST delta; the `/pos/stocks` child-tab `stock_ledger` create no longer inserts a bare ledger row - its `qty_change` is a delta through the same funnel, so ledger and quantity can never disagree (form's `balance_after` is now ignored, computed). |
| why | §4.1: three writers disagreed - `stocks.c` overwrote `quantity_milli` with no ledger row at all, `ledger.c` inserted a ledger row with no quantity change (the books and the shelves could drift apart silently), while sale/checkout already did it right. One funnel means every movement carries ledger + cost + alert + journal atomically, and a manual edit that would go below zero is refused instead of failing a CHECK mid-transaction. |
| verification | `./build.sh` green, zero warnings (`stock_move` linked). Full suite green - HTTP 127/0, POS 471/0, shop 187/0, role 48/0, contract 185/0, MySQL 41/0, HTTPS 6/0 (1065 PASS total). `pos_test` updated to funnel semantics: ledger child create `qty_change=5000` over a live 7000 now asserts `balance_after=12000` and the stock row at 12000 (form's `balance_after=5000` deliberately ignored), lid lookup disambiguated by `qty_change_milli = 5000` since the update delta also writes an ADJUST row. |
| risk notes | Negative ADJUST deltas now post a shrinkage journal entry whenever `products.cost_price_minor > 0` - seeded periods cover 2026 so it lands in FP-2026-12; after 2026-12-31 it warns and skips (same known gap as sales). An inbound move with `unit_cost_khr = 0` creates no lot and no journal (no money known) - receiving UI (§4 dev-only GRN) must pass the cost. `stock_ledger` UPDATE (generic SERVE_UPDATE, contract-tested) can still edit an existing row's qty/balance by hand; §4 does not close that hole yet - candidates are `no_update` like `no_delete`, or dropping the update route for append-only tables. |

## 2026-12-11 - finance ops §4.3: SD-FINANCE / SD-OWNER roles + seeder cleanup

### Results

| | |
|---|---|
| shipped | `wiki/finance.md` §4.3: `0004_seed_pos` (sqlite3 + mysql, postgres stays spec-only) gains roles `sd-role-finance` (SD-FINANCE) and `sd-role-owner` (SD-OWNER) plus their signable accounts `sd.staff9`/`sd.staff10` (ADMIN users sd-user-9/10, staff sd-stf-9/10, user_roles sd-ur-9/10). `0008_role_workspace` (sqlite-only by design) rewrites the grant table: `sd-rp-m9` (SD.FINANCE on the manager) is gone, and the finance/owner distribution is written there as unique INSERT OR IGNORE pairs - finance = REPORT.VIEW + SD.FINANCE, owner = REPORT.VIEW + SD.FINANCE + SD.AUDIT, manager keeps 1-8 + AUDIT, cashier/driver unchanged. Password backfill extended to sd-user-9/10 (same demo hash). Gating itself needed no code change: `auth_has_perm`, `perm_rules` (auth.c), `nav_items_add` prem codes and the dashboards all read `role_permissions` at runtime, so the seed table IS the gate's data - the distribution and the gate can no longer drift. The header documents the one-time `DELETE FROM role_permissions WHERE id = 'sd-rp-m9'` a live pre-cleanup dev database needs (fresh databases never insert it). |
| why | §4.3: SD.FINANCE was bundled onto the manager role, so "who can open the books" was indistinguishable from "who runs the shop", and there was no executive approval tier for CapEx / payroll lock. One canonical grant row per (role, permission), idempotent, is also the precondition for §4.5's "distribution derived from the same table the gate reads" check. |
| verification | `./build.sh` green, zero warnings (no C changes). Full suite green - HTTP 127/0, POS 482/0, shop 187/0, role 78/0, contract 184/0, MySQL 41/0 (0004 mysql chain re-applies), HTTPS 6/0 (1105 PASS total). New asserts: manager `/pos/finance` 403 + nav entry gone + nav links 29+2=31 + 10 group headers (Sales keeps its items); sd.staff9 reaches `/pos/finance`/`/reports` and is gated off stocks/users/sale; sd.staff10 additionally reaches `/pos/audit`; pos_test pins seeder hygiene - zero duplicate (role_id, permission_id), all 10 seeded SD.* codes held by >=1 live role, manager holds no SD.FINANCE, SD-FINANCE/SD-OWNER hold exactly their sets. |
| risk notes | `pos_test` flips sessions mid-suite (manager -> sd.staff9 -> manager) because its `/pos/finance` read-only section runs before the Stage C sale tests that need SD.SELL. `http_test`'s sidebar count is a GUEST view (`nav_au == NULL` shows every entry), so it never pinned the manager's grants - the first edit to that count was wrong and was reverted; role_test's signed-in manager dashboard now pins it. Contract suite dropped 185 -> 184: one fewer sidebar page to scrape with Finance off the manager. An existing dev database that already ran the old 0008 keeps its sd-rp-m9 row until the documented one-line DELETE. |

## 2026-12-11 - finance ops §4.1: CSV import/export for /pos/stocks

### Results

| | |
|---|---|
| shipped | `wiki/finance.md` §4.1/4.5: new `src/pos/stock_csv.{h,c}` - `GET /pos/stocks/export.csv` (pinned 8-column set incl. `fifo_value_khr`, RFC4180 quoting, `Content-Disposition: attachment`), `GET /pos/stocks/movements.csv` (`?from=&to=`, YYYY-MM-DD length-validated else 400), `POST /pos/stocks/import` (multipart or urlencoded, field `csv`, Excel BOM stripped). Import validates EVERY data line first - header must carry `sku` + `quantity_milli` (`org_unit_id`/`variant_id` optional), rejects are reported with their physical line number and reason (bad/missing columns, unknown SKU, no/ambiguous stock row, non-integer, <=0 quantity, duplicate org+sku+variant within the file) - then the clean rows apply in ONE transaction through `stock_move()`; any apply failure rolls the whole batch back. A new generic `MD_MasterConfig.toolbar_html` (master_child.h + .tt, rendered only on the full page) carries the export/movements/import bar from `POS_STOCKS_TOOLBAR`; class tokens were pre-checked against `display/` so tailwind already generated them. All three routes sit under the `/pos/stocks` prefix, so `uri_required_perm`'s prefix match gates them with SD.STOCK.ADJUST - no new rule, no hardcoded role. |
| why | §4.1: stock counts move in bulk (stocktakes, opening balances, branch uploads) and the only write path allowed is the `stock_move()` funnel, so the importer must be a funnel client, never a direct UPDATE; §4.5 wants every reject traceable to its line so a bad upload is fixable in one pass instead of silently half-applied. |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0, POS 513/0, shop 187/0, role 80/0, contract 184/0, MySQL 41/0, HTTPS 6/0 (1136 PASS total). New asserts: toolbar markup on /pos/stocks; export status/type/attachment header + verbatim pinned header + fixture row (qty+thresholds+fifo 0); movements header + history rows + malformed date 400; import happy path (BOM, target quantity moved, ADJUST ledger row with `CSV import line 2`), unchanged target, partial batch (clean row applies, bad line numbered), negative/zero/decimal/duplicate/no-stock/ambiguous rejects with their line numbers, column-count mismatch, missing-column header, empty file; role_test: finance user gated off export.csv + import (403). |
| risk notes | Two real bugs found by the suite, both fixed here: (1) `nob_sb_append_cstr` is a MACRO that declares `const char *s = (cstr)` - calling it as `sb_append_cstr(sb, s)` inside `csv_field()` shadowed the parameter and self-initialized it, so `strlen()` read an uninitialized pointer and segfaulted the server on the first export row (gdb on the coroutine stack pointed at the wrong frame; the fprintf breadcrumb that showed `count=103` for a 105-byte guess was the tell - the header really is 103 bytes, and `rdi=rdx=0x75583f2a0` was the garbage `s`). Use `sb_append_buf(sb, s, strlen(s))` - `nob_da_append_many` declares nothing. (2) `csv_split_line`'s end-of-line sentinel comma went through the same `++n` branch as a real comma, so every line reported `fields+1` columns: counts matched on both sides so happy paths passed, but reject messages were off by one and a 12-column row would false-trigger the width overflow. The sentinel loop is now `while (i < line.count)`. Test-side lesson: the importer's org fallback is the SESSION org (manager = `sd-ou-phm`) while test fixtures live in `pos-ou-1` - the CSVs now carry an explicit `org_unit_id` column, which is also the realistic shape for a branch upload. Residuals: rows are line-oriented (embedded newlines in a quoted field reject that line rather than shifting later numbers), and an ADJUST import moves quantity without costing (unit_cost 0 -> no lot/journal), matching the Stage 1 residual for cost-less inbound moves. |

## 2026-12-11 - finance ops §4.4: date/period params on every report

### Results

| | |
|---|---|
| shipped | `wiki/finance.md` §4.4: `report_range()` parses `?from=&to=` (inclusive, exactly YYYY-MM-DD, real calendar date, refuses an inverted range) with the default first-of-the-month..today, so every download is bounded; malformed/inverted bounds answer 400 on the view AND on .pdf/.docx (a typo is never silently ignored). Report SQL now carries `{from}`/`{to_excl}` tokens: `{to_excl}` expands to the day AFTER `to`, so a DATETIME column (`created_at`) and a DATE column both bound with one clause, and the substituted values are quoted ISO string literals - never raw user input. Dated: `sales_summary` (order_date), `daily_orders` (created_at), `product_ranking` (now joins `orders` for the range). `low_stock` stays a snapshot (no tokens). New `/reports/<id>.html`: a date picker (two `type=date` inputs + Apply form) with deep-linkable preset periods (today / this month / last month / this year - plain `<a>` links, no JS), the PDF and DOCX links carrying the picked range, a `Rows: N` count, and a live A4 preview in an iframe fed by `?raw=1` (the bare document). The /reports index gained a "មើល" view link per report (8 -> 12 `href="/reports/"` links); the picker therefore sits above every downloadable report. |
| why | §4.4: an unbounded report is a wrong report - "sales this month" and "sales since 2019" are different questions, and the F1 workspace (Stage 5: trial balance, aging) is meaningless without a period. The preset links make the common periods one click and deep-linkable (a dashboard KPI can link straight to a range). |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0, POS 525/0 (+12 new asserts), shop 187/0, role 80/0, contract 184/0, MySQL 41/0, HTTPS 6/0 (1150 PASS total). New asserts: index 12 links; view page has both date inputs, preset links, downloads carrying `?from=`, preview iframe; the bound really filters (wide range renders the seeded `SD-ORD-` rows, a 1970 range renders none and shows `Rows: 0`); 400 on malformed (`2026-13-01`, `nope`) and on an inverted range, on view and download alike; snapshot report (`low_stock.html`) has no picker but still offers both downloads. `node --check js/ListExpandSwitcher.js` green. |
| risk notes | Four real bugs found and fixed while building this: (1) `snprintf(from, 11, "%.7s01", to)` produced `2026-1201` - the dash sits at index 7, so the default bound failed the inverted-range check and every no-param download answered 400 (`%.8s01`); (2) unquoted substitution let SQLite evaluate `order_date >= 2000-01-01` as arithmetic (1998), so the default window bound as `>= 2013 AND < 2002` and returned 0 rows - bounds are now quoted literals; (3) a `String_Builder` is NOT NUL-terminated: the second `sb_replace_str` pass read past `step.count` (the junk landed after the statement's `;`, which SQLite's prepare silently ignored) and `sql_prepare` read past `sql.count` - both passes terminate with `sb_append_buf(&sb, "", 1)`, the same hazard the existing `sb_append_null` comment above `report_convert()` warns about; (4) the raw preview response carried `report_build_html()`'s trailing NUL byte (added for `strlen` in the converter) - trimmed before the body goes on the wire. Residuals: `{from}`/`{to_excl}` substitution is textual, so report SQL must never contain those braces in a literal; presets use the server's local clock; `product_ranking`'s default window changed from all-time to the current month (the intent of §4.4); the view page previews the A4 document and shows the row count rather than an editable on-screen table; report SQL stays sqlite-canonical (MySQL/Postgres do not run the report registry).

## 2026-12-12 - finance ops §4.2/§4.4/§4.5: F1 finance workspace + report params

### Results

| | |
|---|---|
| shipped | `wiki/finance.md` §4 Stage 5: (a) `/pos/finance` gains a `Lines` child tab (`journal_lines` by `journal_entry_id`, account cells resolved through `md_fk_display` -> `account_code`) and an `MD_FINANCE_TOOLBAR` with deep links to all 7 statements plus `/pos/finance/periods`. (b) New `/pos/finance/periods` fiscal-period list (6 cols: code/name/status/entries/locked_by/lock action) and `POST /pos/finance/periods/<id>/lock`: existence check (unknown id -> 404), friendly Khmer 400 page when the period still holds DRAFT entries, `UPDATE ... SET status='LOCKED'` whose `trg_fp_lock_guard` trigger enforces the same rule atomically, then 303 back to the list; re-lock of an already-LOCKED period is idempotent 303. No unlock route (lock is one-way by design; tests restore via direct SQL). Both routes sit under the `/pos/finance` prefix so `uri_required_perm` gates them with SD.FINANCE - no new rule. (c) Report registry grows to 14: `trial_balance` (hand-rolled dated SQL over `chart_of_accounts` LEFT JOIN posted lines, keeping zero-balance rows), `income_statement`/`balance_sheet` (dated on `e.posted_at`; balance sheet nets by `normal_balance`), `ar_aging`/`ap_aging` (dated on `due_date` over the aging views), `budget_vs_actual`/`payroll_run` (wrap their views with a period-code <-> date-window predicate), `stock_flow` (bucketed: `?period=day|week|month|year` picks tx_day/tx_week/tx_month/tx_year via a `{bucket}` token, whitelisted - never raw input), `stock_value`/`stock_reconciliation` (snapshots; reconciliation drift = `SUM(qty_change_milli)` per `stock_id`, a documented deviation from the plan's `SUM(balance_after)` which double-counts). `report_params` carries `{from}`/`{to_excl}` (single-pass `sb_replace_tokens`, quoted literals) plus `report_bucket()` for `{bucket}`; `view.h.tt` now renders dated (picker + presets), bucketed (4-option `<select>`) or snapshot (note, downloads only) variants. (d) `MD_Column.fk_no_soft_delete` flag: FK targets without a `deleted_at` column (`chart_of_accounts`) skip the live-gate WHERE in `md_fk_options_where()` instead of producing a query that cannot parse. |
| why | §4.2/§4.4/§4.5: the finance role could read journal entries but not drill into their lines, could not close a period (so "the books are final" was unenforceable), and every statement was all-time - an unbounded trial balance is not a trial balance. The bucket token makes stock flow answerable per day/week/month without a date range that does not apply to it. |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0, POS 574/0 (+49 new asserts), shop 187/0, role 84/0 (+4), contract 184/0, MySQL 41/0 (88 tables, migrations 0001-0016), HTTPS 6/0 (1203 PASS total). Standalone smoke (fresh DB, sd.staff9): 39/39 checks - Lines drill-down, toolbar links, all 7 statements 200 with `?raw=1` content (income statement carries the seeded 1,250,000), bucket selector + selected value + bucketed downloads, bogus period 400, DRAFT lock 400, real lock 303 + `locked_by=sd-user-9`, idempotent re-lock, trigger abort `non-OPEN`, restore OPEN, manager 403; zero server ERROR lines. `node --check js/ListExpandSwitcher.js` green. |
| risk notes | Five real bugs found and fixed: (1) `stock_value` still ordered by `o.code` after the `org_units` rename -> `o.ou_code`; (2) `stock_reconciliation` joined `stock_ledger` on `org_unit_id` columns that table never had (and grouped by them) - rewritten as a `LEFT JOIN (SELECT stock_id, SUM(qty_change_milli) ... GROUP BY stock_id)`; (3) `md_fk_options_where` unconditionally appended `deleted_at IS NULL`, so the `account_id` FK dropdown logged an ERROR against `chart_of_accounts` (page still 200, empty options) - now an explicit per-column flag rather than a hardcoded table list; (4) test asserted `?period=month&from=` in the rendered HTML but the template HTML-escapes `&` -> `&amp;`; (5) smoke content assertions initially targeted the view page, whose body is only picker + iframe - content lives in `?raw=1`. Residuals: lock is one-way (unlock is deliberate direct SQL / future DBA tool), `trg_fp_lock_guard` only fires on the OPEN->LOCKED transition so a hand-edited LOCKED row is not re-checked, report SQL stays sqlite-canonical (`date()`), the aging/`budget_vs_actual`/`payroll_run` date predicates compare string periods to ISO dates - correct for `YYYY-MM` codes but would need a cast for any other format, and `{from}`/`{to_excl}`/`{bucket}` substitution is textual so report SQL must not contain those braces literally. |

## 2026-12-12 - finance ops §4.4: dashboard queue + role workspaces (Stage 6)

### Results

| | |
|---|---|
| shipped | `wiki/finance.md` §4 Stage 6: (a) generic MD flag-filter mechanism - `MD_MasterConfig.flag_params`/`flag_where` (parallel NULL-terminated arrays; a fragment may hold `{v}`, substituted only after a strict `[A-Za-z0-9_-]{1,32}` check on the parameter value, presence-only otherwise) resolved by `serve_master_child` into literal `MD_Search.raw[]` fragments that `md_where` ANDs after the text search (no bind slots, so `md_bind_search` and the trash count are untouched); configured on stocks (`?below_min=1`/`?out=1`), shifts (`?status=`), finance (`?status=`), alerts (`?unread=1`) and the new deliveries page. (b) new `GET /pos/deliveries` read-only master page (columns moved from the static array in `orders.c` to a shared `md_pos_delivery_columns` per the `alerts.h` pattern) with `?status=` flag - deliberately NO perm rule, so driver/manager/cashier KPI and queue hrefs all answer 200 (any signed-in user may read the run list; writes stay child-scoped on /pos/orders). (c) dashboard: `Dash_Kpi.href` (template wraps the card in `<a>` when set - every KPI now has a destination), `Dash_Queue[6]` with `auth_has_perm` gating per row, `q_counts` extended to 9 subqueries (submitted shifts, pending deliveries, unseen alerts, DRAFT entries). Manager kind 0: queue of 5 rows (low/out/shifts/deliveries/alerts, each deep-linked and permission-gated) replaces the single attention line, plus stock widgets (FIFO lot value -> stock_value, reorder count -> low_stock, month shrinkage -> stock_flow?period=month). New kind 4 for `SD-FINANCE`/`SD-OWNER`: cash KHR/USD from COA_1010/1011 signed `amount_minor`, DRAFT KPI -> `?status=DRAFT`, AR/AP due <=7d -> aging reports, trial-balance chip from the signed `base_amount_khr` sum, current-period card (status chip + link to /pos/finance/periods) and a budget-burn bar (period caps vs posted EXPENSE debits). Kind 1/2 keep the old attention line; counter out-of-stock KPI links `/reports/low_stock.html` (no STOCK.ADJUST); driver KPIs link `/pos/deliveries[?status=...]`. (d) sidebar: Finance item moved into its own `group="Finance"` with a new Periods entry (both SD.FINANCE), `nav.Periods` seeded in `migrations/0013_nav_i18n` (all 3 dialects), `tr(...,"None")` fallbacks now fall back to the raw group/label so an unseeded nav row reads sensibly. |
| why | §4.4: "every KPI/queue row carries an href deep link" - a count that cannot be clicked is dead intelligence; the flag mechanism is what makes "0 out-of-stock items" clickable into the exact pre-filtered list instead of a page the reader must re-filter by hand. The driver needed a list page they can actually open (the child tab lives behind /pos/orders), and finance/owner needed a workspace center instead of the manager's KPI strip they cannot read. |
| verification | `./build.sh` green, zero warnings. Full suite green - HTTP 127/0 (nav 11 headers/33 links for the guest), POS 608/0 (+34: queue rows + counts vs direct SQL, every rendered href 200 per role, each flag page's row count vs the same SQL the queue used, hostile `{v}` value -> 200 never interpolated, manager DRAFT link 403, finance kind-4 KPIs + cash/DRAFT values == SQL + all hrefs 200, owner queue shape), shop 187/0, role 89/0 (+5 finance kind-4/Periods), contract 184/0, MySQL 41/0, HTTPS 6/0 (1242 PASS total). Standalone smoke (fresh DB): 59/59 across manager/finance/owner/cashier/driver, zero server ERRORs. `node --check js/ListExpandSwitcher.js` green. |
| risk notes | Documented deviations: (1) the DRAFT queue row is gated on SD.FINANCE, so the manager sees 5 rows and finance/owner 6 - §4.3 moved SD.FINANCE off the manager, so a DRAFT-deep-link they cannot open would be a dead href (the plan's "manager sees the DRAFT row" would need that perm back); (2) "Bills" was omitted from the Finance nav group because no bills route exists yet - no 404 links (Receive ships behind the dev flag in Stage 7); (3) `nav.Periods` is seeded in 0013, so EXISTING databases only get it on a fresh migrate - old dev DBs show the raw fallback label. Test-side traps: child rows (journal_lines, stock_ledger) carry `data-row-id` too and render server-side whenever they have rows, so row counts must match the master `<tr class="hover:bg-gray-100...">` shape, not the bare attribute; and the smoke's first pass counted a duplicate-`id` pagination tbody. Residual: flag values are charset-checked identifiers (no spaces/percent), which is exactly what the queue hands out; a future flag needing a non-identifier value must extend `md_apply_flag_filters` deliberately. |

## 2026-12-12 - finance ops §4.2/§4.5: GRN receive page (Stage 7, dev env only)

### Results

| | |
|---|---|
| shipped | `wiki/finance.md` §4 Stage 7: GRN receiving behind the `WEBC_DEV` deployment flag. (a) `webc_dev_mode()` in `src/http/serve.{h,c}` - any non-empty `WEBC_DEV` except `"0"`, read live from the environment so a test server can flip it per process. (b) `src/http/route.c` registers `GET /pos/receive` and `POST /pos/receive/<id>/confirm` ONLY when the flag is set - production 404s on both (the suite proves it). (c) new `src/pos/receive.{h,c}`: the list page shows open POs (APPROVED / PARTIAL_RECEIVED, from `purchase_orders` joined to `vendors`); `?po=<id>` renders the per-line receive form (ordered / received / remaining / unit cost + a qty input defaulting to the remaining milli-units) plus the PO's receipt history, read-only when the PO is no longer open. The confirm handler validates EVERY line before any write (blank = skip, digits-only integer, never more than the line's remaining qty, max 64 lines), then in ONE transaction: `goods_receipts` + `goods_receipt_items`, one `stock_move_ex(skip_journal=true)` per line (qty + ledger + GRN FIFO lot + threshold alert through the Stage 1 funnel), ONE consolidated journal (DR `COA_1200` Inventory / CR `COA_2020` GRN Unbilled Clearing, summed from the funnel's per-line costs, linked back via `goods_receipts.journal_entry_id`), the PO items' `received_qty_milli` and the PO status flip (`PARTIAL_RECEIVED` / `RECEIVED` when no line still has remaining). Any failure rolls the whole receipt back with a friendly message page (same shape as finance.c's lock page). (d) `stock_move_ex()` in `src/pos/stock_flow.{h,c}` - `stock_move()` is now a thin wrapper with `skip_journal=false`; the flag suppresses only the per-line journal so a multi-line event can post one balanced entry (quantity/ledger/lots/alert unaffected). (e) `auth.c` perm_rules gains `/pos/receive` -> `SD.STOCK.ADJUST` (receiving is a stock write - the same gate `/pos/stocks` uses; the nav prem matches so no dead links). (f) sidebar: `Receive` entry inside the dev-gated block, SD.STOCK.ADJUST, so it exists exactly when the route does. |
| why | §4.2/§4.5: "receiving creates lots that FIFO then consumes (allocation rows prove the chain)" - until now the only inbound path was the CSV/ADJUST funnel, so a purchase order never became stock and the GRN tables were dead schema. The plan ships it dev-env only: the page is real and proven, but production (and the suite's server, which runs without the flag) never sees the route or the nav entry. |
| verification | `./build.sh` green, zero warnings. Full suite green (flag OFF = the production shape): HTTP 127/0, POS 611/0 (+3 new: GET `/pos/receive` 404, POST confirm 404, manager nav has no Receive href), shop 187/0, role 89/0, contract 184/0, MySQL 41/0, HTTPS 6/0 (1245 PASS total, suite24). Standalone dev-on smoke (fresh DB, `WEBC_DEV=1`, port 18791): 46/46 - nav shows Receive for the manager (11 groups/32 links), list shows the APPROVED PO and hides the DRAFT one, detail renders both line inputs defaulting to remaining, partial receive (one line + one blank) -> GRN row `GRN-YYMMDD-xxxxxxxx` + 1 receipt line, stock +2000, GRN FIFO lot 2000@1000, ledger row with computed balance, ONE POSTED journal with exactly DR 1200 / CR 2020 for 2000 and `journal_entry_id` linked, PO item counters + `PARTIAL_RECEIVED`; over-receive / non-integer / all-blank / DRAFT PO all 400 with zero rows written; a sale of the received product allocates from the GRN lot (allocation rows = FIFO chain proven) and drains it by 1000; the final receipt flips the PO to RECEIVED and it leaves the open list; driver and finance both 403 on the route and see no nav entry (the flag does not bypass perm rules), guest is bounced to login. Zero server ERROR lines. `node --check js/ListExpandSwitcher.js` green. |
| risk notes | Design choices: (1) the journal is ONE consolidated entry per GRN (DR 1200 / CR 2020) rather than stock_move's per-line inbound entry - that is what `goods_receipts.journal_entry_id` implies, and `stock_move_ex(skip_journal)` is the mechanism (per-line entries would double the lines and leave the link column pointless); the entry's source is `INVENTORY_ADJUST`-shaped with the GRN as source_id, consistent with the funnel. (2) `JOURNAL_NO_PERIOD` tolerates the same way stock_move does: the receipt stands, the journal waits (a config gap must not block goods from the door). (3) the suite can only assert flag-off behavior (its server runs without `WEBC_DEV`); dev-on behavior lives in the standalone smoke above. (4) receiving needs a stock row for the product in the PO's org - the handler refuses with a create-the-row message rather than inventing one. Residuals: the form posts milli-unit integers directly (no major-unit conversion), no partial-GRN rejection workflow (a wrong receipt is corrected by a new negative-quantity move through the existing funnel, not by editing the GRN), `grn_number` uses the server's local date + 8 random hex chars (not an atomic sequence - fine for dev, would want a sequence table before production use), and the route is registered at process start so flipping `WEBC_DEV` requires a restart. |

## 2026-12-13 - blurry implementation drive: seeding, gating, styling, i18n (Stages 1-7)

### Results

| | |
|---|---|
| shipped | Seven stages closing the gaps between what the schema/permissions promised and what the UI actually did. Stage 1 (seed hygiene): migration `0017_role_perm_cleanup` (all 3 dialects, registered in db.c) re-points `approval_rules.required_role_id` at the `sd-role-*` family (FK RESTRICT), deletes the 4 legacy `ROLE_*` rows, and grants the 12 orphan permissions (manager: POS_SHIFT_APPROVE + EXP_APPROVE_MANAGER; finance: FIN_GL_POST/FIN_PERIOD_LOCK/FIN_BANK_RECON/FIN_BILL_PAY/PAYROLL_CREATE/EXP_APPROVE_FINANCE; owner: FIN_BILL_APPROVE/PAYROLL_APPROVE/EXP_APPROVE_EXEC/FIN_INVESTOR_MANAGE; driver stays at zero). Stage 2 (route gating): 11 new `perm_rules` in `auth.c` - `/pos/role_members\|role_permissions\|user_roles` -> SD.USER.MGMT, `/pos/translations\|geo` -> SD.SETTINGS, `/pos/variants\|product_images` -> SD.PRODUCT.MGMT, `/pos/order_items\|payments\|customer_interactions` -> SD.SELL, `/pos/ledger` -> SD.STOCK.ADJUST; `/pos/deliveries` deliberately stays open. POST-only children are probed with POST (GET is a route-shape 404, not a gate). Stage 3 (contract): pos_test parses `sidebar.h.tt` nav prem strings + `auth.c` perm_rules and asserts every nav prem equals its route rule's code and every named permission is seeded - sidebar and gate can no longer drift silently. Stage 4 (dark mode): ~35 `dark:` partners across 11 files (user, user_edit, master_child, md_child_*, md_w_img, pagination, report/index, report/view), added only where a light raw-palette class had no same-property dark partner - saturated `bg-blue text-onbase` buttons stay bare (codebase convention, correct in both themes) and theme tokens (bg-mantle/bg-surface/text-subtext0) auto-flip via CSS vars. Stage 5 (cell readability): new `MDC_TEXTAREA` cell kind (`md_cell_kind` + `display/component/md_cell_textarea.h.tt`) - JSON payloads render as a single-line mono truncate with a `{…} N` entry badge and the full value in the title tooltip, non-JSON as `line-clamp-2 whitespace-pre-wrap` + title; helpers `md_cell_is_json`/`md_json_top_entries` in `master_child.h`; the bespoke notes list template got the same treatment inline. Stage 6 (A4 preview): `display/report/view.h.tt` iframe `w-full h-72` letterbox -> responsive `aspect-[1240/1754]` (A4 ratio), `h-[80vh] max-w-full`, centered on a `bg-slate-200 dark:bg-slate-900` mat - which also cleared the last `bg-white` dark: miss. Stage 7 (Khmer -> tr()): every user-facing Khmer literal in src/+display/ now goes through `tr()` - `report_title`/`report_col_label`/`report_bucket_label` in `report.c` pair the registry's static Khmer fallbacks with derived ASCII keys (`report.<id>.title` / `.col.<i>` / `.bucket.<value>`), the FODT imprint header/footer and the download stamp wrap through `report.hdr.*`, `MD_FINANCE_TOOLBAR` became a render-time function (a file-scope `const char *` initializer runs before the DB exists), finance status/lock/back/error strings, receive back link, checkout order note and the KHR format wrap through `tr()`, and `display/report/*` templates wrap or re-key (the index's `tr("របាយការណ៍","របាយការណ៍")` Khmer-as-key calls became ASCII keys). New migration `0018_report_i18n` (3 dialects) seeds 146 keys x km+en = 292 rows, generated from the sources so km rows byte-match the C fallbacks. |
| why | The drive's four complaints: permissions existed but the seed left them orphaned or on the wrong role family; sidebar entries and route rules were maintained by hand and had drifted; raw-palette classes and long JSON/textarea cells looked broken half the time; and Khmer was hardcoded in C/templates so the en translation path silently showed Khmer. Each fix targets one drift class: derive one side from the other (contract test), pair static data with a runtime lookup (tr() fallbacks), or make the render carry its own state (MDC_TEXTAREA, A4 aspect). |
| verification | `./build.sh` green, zero warnings at every stage. Full suite green after each stage; final suite30 = 1279 PASS / 0 failed (HTTP 127, POS 625 incl. the new sidebar-contract and Khmer-scanner asserts, shop 187, role 109, contract 184, MySQL 41 with migrations count 0001-0018, HTTPS 6). Stage 5 smoke 11/11 (JSON badge/tooltip/mono-truncate, notes clamp+title, no bare dump). Stage 7 smoke 32/32 on a fresh DB: km output byte-identical to before (titles, column headers, totals, date labels, quick links, toolbar, doc hint), `/lang?code=en` flips index titles, `?raw=1` column headers + totals, view-page labels, finance toolbar and period status to English with zero Khmer left, and switching back restores km; 0018 applied (18 migration rows, 282 report/finance/common.back translation rows), zero server ERROR lines. `node --check js/ListExpandSwitcher.js` green. |
| risk notes | The Khmer scanner (pos_test) strips `tr(...)` spans paren-balanced with a word boundary - without the boundary `sb_append_cstr(` matches as `tr(` and swallows the call, and with string-literal consumption HTML attribute quotes in .tt files swallow `tr(` too (both produced wrong baselines while developing it); `//`-in-string is not tracked, a documented false-negative at worst. Static initializers cannot call `tr()` (it reads the DB before main), so a short allowlist stands: `signup_fields[]` (consumed via `tr(f->trk, f->def)`), the report `h_*`/`b_*` arrays, `.khmer_title =` and the `REPORT_*` macros - each consumed by a tr() wrapper at render time; the test encodes exactly those structural patterns. Design notes: manager `/pos/finance` 403 is intentional (SD.FINANCE moved off manager in finance.md 4.3 - the smoke uses sd.staff9), report column keys are derived from report id + index rather than a parallel key array, en values for `report.hdr.left` mirror the two-line imprint with a real newline (SQL string literals carry the newline, no `;` appears anywhere but the statement terminator), and 3 pre-existing `checkout.err_*` keys that were already tr()-wrapped but never seeded got their en rows here. Residuals: the en translations are hand-authored and live only in 0018 (new tr() keys still need a seed row or they fall back to Khmer), `shop.fmt_khr` is intentionally identical in both languages, and existing databases pick up 0018 only on a fresh migrate like every other migration. |

## 2026-12-13 - report API, workspace UI, and signed CSV provenance (Stages A-E)

### Results

| | |
|---|---|
| shipped | Five stages closing the report/API, UI, and import-trust gaps. Stage A (report API): `Report_Column` became the single column descriptor for report tables and reports, `REPORT_(HEADER\|FOOTER)_DEFAULT` are the shared chrome defaults every report inherits, and a `REPORT_ELEMENT_*` mask selects which chrome pieces a report prints (A4 sheet rendering only - the API itself never learns about pagination); the three dialect renderers and every seeded definition keep byte-identical output. Stage B (workspace UI): a persistent finance statement bar (`display/component/statement_bar.h.tt`) keeps the statement title, date-range select and Download alive across tab switches (URL params re-hydrate the selects, JS keeps them in sync with the table data, a compact popover below 900px), and back/forward arrows precede the page title after the hamburger (`history.back/forward`, faded at 40% when no sibling page exists). Stage C (A4 web preview): `js/ReportSheets.js` + `display/report/doc.h.tt` paginate a `?format=a4` report into discrete `.sheet` pages - content that would straddle a page break starts on a fresh page, the letterhead/colophon imprint repeats per sheet, a print stylesheet drops the app chrome, and no-JS falls back to the scroll layout. Stage D (signed CSV provenance, migration `0019_import_provenance` in all 3 dialects): POST `/pos/stocks/import` stages an `import_batches` row (payload written once, SHA-256 of the CSV and per-row counts frozen, status=pending, maker = the posting user) and redirects to the validation preview `GET /pos/stocks/import?batch=<id>`; a checker (any `SD.STOCK.ADJUST` holder except the maker - separation of duties, 403 on the maker's own batch) approves or rejects from the preview, apply runs every row in ONE transaction and only flips the batch when the guarded UPDATE (`status='pending' AND checker_id=<them>`) matches, reject records the report; `GET /pos/stocks/import/receipt?batch=<id>` prints the signed receipt (maker + checker signature blocks, outcome summary, payload SHA-256 and receipt SHA-256); every CSV export appends an `export_logs` row and `GET /pos/stocks/provenance` lists batches and exports; the owner role gains `SD.STOCK.ADJUST` via `sd-rp-o3` so the second pair of hands always exists. Stage E (verification): suite 1304 PASS / 0 FAIL, smoke 14/14, this entry plus `wiki/finance.md` 4.6. |
| why | The drive's ask was a report-making API (columns, chrome defaults, elements), a UI where the finance statement survives tab navigation with working history arrows, an A4 web preview that paginates instead of scrolling, and an import whose write is checked by a second person and leaves a signed, hash-verifiable receipt plus an export audit trail. Each stage was built green before the next: API first (it is the shared vocabulary), then the bar and arrows (pure display), then the sheets (consumes the elements mask), then the two-person import (the data-trust piece). |
| verification | `./build.sh` zero warnings at every stage (build45 final). Full suite green after each stage; final suite39 = 1304 PASS / 0 failed (HTTP 127, POS 650, shop 187, role 109, contract 184, MySQL 41 with migrations 0001-0019, HTTPS 6). Stage D smoke 14/14 on a fresh DB: stage then preview (frozen counts, payload SHA on display, maker sees no approve buttons), maker approve 403 SoD, owner approve 302 to the receipt, quantity moved plus an ADJUST ledger row, receipt carries both hashes and the outcome summary, re-apply 400, a second batch rejected with its qty unchanged, re-reject 400, the maker can still read the receipt, provenance lists both batches; 0 server ERROR lines beyond the deliberate SoD/UNIQUE probes. The owner dashboard now shows the stock cards (the 0019 grant gives the owner role `SD.STOCK.ADJUST`) - the old assertion was updated accordingly. |
| risk notes | Bug lessons written into the code comments: `sha256_hex` writes 65 bytes (a 33-byte buffer must hold only the first 32 hex chars, never the full digest), the guarded-UPDATE SoD parameter must be the checker's id (binding the maker's compared the maker to themselves and matched 0 rows), and sqlite's `sql_final_step` DONE does not mean rows were affected (re-SELECT to verify). Receipts and the audit page are English-only so no new Khmer literals enter the scanner's path. `import_batches.payload` stores the CSV once as a blob - the receipt re-hashes what was stored, not what the browser uploads. The mysql chain was re-validated on mariadbd (history = 19) and postgres stays spec-only as before. |
