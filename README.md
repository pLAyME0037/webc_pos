# WEBC_POS(7) — Webc POS & Storefront Manual

## NAME

`webc_pos` — a self-contained C web application combining an e-commerce
storefront, a point-of-sale back office, accounting reports, stock CSV
maker/checker workflow, and a template/CRUD toolkit. Built on a small
coroutine HTTP server (`webc`), an in-tree C compiler driver (`nob`), an HTML
template compiler (`tt`), and a pooled SQL layer over SQLite, MySQL, and a
stub PostgreSQL driver.

## SYNOPSIS

```text
./build/bin/nob [target]
./build/bin/webc [global-options] [command] [command-arguments]
./build/bin/webc serve [port]          # HTTP server, default 127.0.0.1:8080
./build/bin/webc dev [port]            # watch + rebuild + relaunch
./build/bin/webc seed                  # baseline + demo data (+ geo)
./build/bin/webc version               # print build timestamp
./build/bin/webc help [command]        # help for a command or prefix
./test/run.sh                          # full test suite
```

```text
webc [--debug[=topic,...]] [--no-debug] serve 8080
webc --debug=http,sql serve
WEBC_DEBUG=all webc serve 8080
WEBC_DB=/tmp/shop.db WEBC_DEMO=1 webc serve
```

## DESCRIPTION

`webc_pos` is one process that serves both the customer-facing shop and the
administrative POS workspace.

* **Storefront** (`/`) lists active products with category filtering, search,
  paging, product pages, reviews, guest cart (`webc_cart` cookie), checkout,
  order receipts, and customer self-service accounts.
* **Authentication & multi-account** (`/login`, `/signup`, `/logout`,
  `/accounts`, `/switch`, `/account/*`) supports admin/staff accounts and
  permanent customer accounts, including claiming guest-checkout rows by phone.
* **POS back office** (`/pos/*`) exposes master-detail CRUD pages for catalog,
  sales, parties, access control, configuration, monitoring, and geo data;
  a dedicated in-store sale screen; GRN receiving (dev-only); finance periods
  and period locking; stock CSV export/import with maker-checker approval.
* **Reports** (`/reports/*`) render SQL-backed business statements as HTML,
  PDF, or DOCX via headless LibreOffice conversion.
* **Toolkit** provides a generic master-child CRUD engine (`serve_master_child`),
  a template language compiled from `display/**/*.h.tt`, i18n (`tr()` and
  `webc_lang`), request-scoped debug topics, and a pooled DB layer.

The default database is a SQLite file at `~/sqlite3/webc_c/db`; a separate
geo database defaults to `<primary dir>/geo.db`. Migrations and baseline seed
run automatically on first open in a single bootstrap transaction. Demo data
is added when `WEBC_DEMO=1` (or `webc seed`).

### Architecture at a glance

```text
browser / curl
    │
    ▼
coroutine HTTP server (src/http/serve.c)
    │  builds Serve_Context: method, uri, query, headers, cookies, body
    ▼
route_request() (src/http/route.c)
    ├─ i18n_begin(sc)          request language (cookie/query/header)
    ├─ auth_gate(sc)           staff prefixes require live session
    ├─ perm_gate(sc)           page-level RBAC permission check
    ├─ route match             exact / prefix / id-action
    └─ 404
    ▼
handler (src/shop, src/auth, src/pos, src/report, …)
    ├─ db_acquire(DB_PRIMARY|DB_GEO)  pooled handle
    ├─ forms in sc->request / sc->body
    ├─ templates compiled from display/**/*.h.tt into build/h_to_html/
    └─ http_render_response / _attachment / _redirect, serve_error, serve_ok
```

HTTP responses set `Cache-Control: no-store`, `Connection: close`, and an
explicit `Content-Length`. Forms are sent as
`application/x-www-form-urlencoded`; file uploads use `multipart/form-data`.

### Source layout

```text
src/http/       server, Serve_Context, router, HTTP utils, static files
src/db/         Dialect-neutral SQL layer, migrations, seeds, pooled stores
src/core/       template runtime/macros, debug session, form/JSON helpers
src/layout/     header/footer/page shell, master-child engine, paging
src/auth/       sessions, login/signup, RBAC gate, accounts
src/shop/       storefront, cart, checkout, reviews
src/pos/        POS masters, sale, receiving, finance, stock CSV, geo
src/report/     report registry, HTML/PDF/DOCX generation
src/i18n/       language selection and translation lookup
src/tt.c        HTML template compiler (standalone)
display/        *.h.tt templates (compiled to build/h_to_html/)
migrations/     numbered SQL migrations (SQLite/MySQL variants)
seeds/          baseline/demo/geo seed SQL
js/, css/       client assets (css/output.css is Tailwind output)
resource/       images and static resources
test/           Python test suites and run.sh harness
wiki/           deeper design notes (cli, templates, database, testing)
```

## BUILD

Requirements: a C compiler, `build-essential`, and `wget` on Linux/WSL.
The Tailwind CLI (`tailwindcss-linux-x64`) is optional and only needed when
regenerating `css/output.css`. Optional features are detected at build time:

* MariaDB/MySQL client library → sets `WEBC_HAVE_MARIADB` (enables
  `mysql:` DSNs and `mysql_test.py`).
* OpenSSL → sets `WEBC_HAVE_OPENSSL` (enables TLS and `https_test.py`).

Build:

```sh
./build.sh
```

`build.sh` compiles `nob.c` to `./build/bin/nob` if missing, then runs it.
`nob` runs `tt` over `display/**/*.h.tt`, generates `build/build_time.h` and
`build/bundle.h`, and links `./build/bin/webc` (and `./build/bin/tt`).
Regenerate manually with:

```sh
./build/bin/nob
```

`./install` is a convenience bootstrap that clones the repo to
`~/github/webc_pos` and prints dependency instructions.

## QUICKSTART

```sh
# 1. Build
./build.sh

# 2. Run with an isolated demo database
mkdir -p /tmp/webc_demo
WEBC_DB=/tmp/webc_demo/shop.db WEBC_DEMO=1 ./build/bin/webc seed
WEBC_DB=/tmp/webc_demo/shop.db WEBC_DEMO=1 ./build/bin/webc serve 8080

# 3. Visit
#    Storefront : http://127.0.0.1:8080/
#    Dashboard  : http://127.0.0.1:8080/dashboard  (staff login)
#    POS        : http://127.0.0.1:8080/pos/products
#    Reports    : http://127.0.0.1:8080/reports
#    Version    : http://127.0.0.1:8080/version
```

Demo seeding creates admin/staff users, categories, products, inventory,
customers, and geo data so every workspace is populated.

## COMMANDS

All commands accept global debug options before or after the command name.
The default command when none is given is `help`.

### `serve [port]`

Starts the HTTP server bound to `127.0.0.1` (not configurable from the CLI),
port default `8080`; a positional argument overrides the port with `atoi`.
Acquires/validates the primary and geo databases on startup (migrations +
seed happen on first open).

```sh
./build/bin/webc serve
./build/bin/webc serve 9000
./build/bin/webc --debug=session,http serve 9000
```

### `dev [port]`

POSIX-only watch loop. Hashes mtimes/sizes under `display/`, `src/`, `css/`,
`js/`, `resource/`, `migrations/`, `seeds/`, and `nob.c` (skipping
`css/output.css` and the SQLite amalgamation). On change it stops the server,
runs `./build/bin/nob`, and relaunches `webc serve <port>`. Build failures are
logged and retried on the next change. A busy port stops the watcher with a
clear error. On Windows `dev` refuses and suggests `webc serve`.

```sh
./build/bin/webc dev 8080
```

### `seed`

Sets `WEBC_DEMO=1` for the process, then acquires the primary and geo DBs.
Baseline data is seeded in the bootstrap transaction; demo data runs when
`WEBC_DEMO` is on; geo seed loads the geo database. Fails nonzero if either
database is unavailable.

```sh
WEBC_DB=/tmp/demo.db ./build/bin/webc seed
```

### `version`

Prints `WEBC BUILD TIME: <timestamp>` to stderr. The same value is rendered on
`/version`.

### `help [command]` / `-h` / `--help`

Shows usage, or the full description of the command matching a prefix. An
unknown command prints `ERROR: unknown command '<name>'` and exits 1. An
ambiguous prefix lists all matches.

## DEBUG FLAGS AND ENVIRONMENT

Global switches may appear anywhere in `argv` and are stripped before command
dispatch:

| Flag | Meaning |
| --- | --- |
| `--debug`, `--debug-session` | enable every topic (`all`) |
| `-d` | short alias for `--debug` |
| `--debug=topic,...` | enable listed topics only |
| `-d=topic,...` | short form with topics |
| `--no-debug`, `--no-debug-session` | disable debug, overriding env |

Topics: `all`, `session`, `http`, `sql`, `tr`, `template`, `build`.
Aliases accepted: `lifecycle`/`config`→session, `request`/`route`/`routes`→http,
`db`/`query`→sql, `i18n`/`lang`→tr, `tt`/`templates`→template,
`watch`/`dev`/`nob`→build. Separators are comma, space, tab, or `+`.
An unknown topic spelling falls back to `all` so a diagnostic session never goes
silent. On/off words: `1/on/true/yes/all` and `0/off/false/no/none`; empty value
means all.

Environment: `WEBC_DEBUG` (or `WEBC_DEBUG_SESSION`) supplies the default
session. `webc` exports the resolved spec to `WEBC_DEBUG`, `WEBC_DEBUG_SESSION`,
`TT_DEBUG`, and `TT_DEBUG_SESSION` so `dev` rebuilds and the template compiler
inherit it; `--no-debug` unsets all of them for children. Logs go to stderr
with a `DEBUG webc:` prefix. Example output topics:

* `session` — startup summary: command, topics, DSN, `WEBC_DEFAULT_SQL`.
* `http` — request/response lines.
* `sql` — prepared statements, migrations, bootstrap phases.
* `tr` — translation hits/misses.
* `template` — `tt` compile chunks and source mapping.
* `build` — `dev` spawn results and coordination.

## ENVIRONMENT VARIABLES

| Variable | Purpose |
| --- | --- |
| `WEBC_DB` | highest-priority DSN override |
| `WEBC_CONNECTION_STRING` | DSN override if `WEBC_DB` unset/empty |
| `WEBC_DEFAULT_DSN` | compile-time constant in `src/webc.c` (default `~/sqlite3/webc_c/db`); edit and rebuild to change the fallback |
| `WEBC_GEO_DB` | explicit geo DB DSN |
| `WEBC_DEFAULT_SQL` | pin dialect (`sqlite`, `mysql`, `postgres`) when the DSN has no scheme |
| `WEBC_DEMO` | truthy (non-empty, not `0`) → seed demo data |
| `WEBC_DEV` | enables dev-only routes (`/pos/receive*`) and related UI |
| `WEBC_ALLOW_REBUILD` | truthy → on schema mismatch rebuild primary DB after backup; otherwise abort |
| `WEBC_TRACE_MIGRATION_QUERIES` | if set at all, trace migration queries |
| `WEBC_DEBUG` / `WEBC_DEBUG_SESSION` | default debug topics |
| `HOME` | expands leading `~/` in DSNs |

DSN forms:

```text
~/sqlite3/webc_c/db
/tmp/demo.db
mysql:user=root;password=secret;database=webc_pos;socket=/run/mysqld/mysqld.sock
postgres:host=127.0.0.1;port=5432;database=webc   (stub driver)
```

Resolution order: `WEBC_DB` > `WEBC_CONNECTION_STRING` > `WEBC_DEFAULT_DSN`.
If the resulting string is empty, no connection is attempted and DB-backed
routes fail with a "no database configured" style error. Tilde expansion uses
`HOME`. For non-SQLite primary DSNs the derived geo path directory is `.`;
for SQLite it is the primary file's directory, producing `<dir>/geo.db` unless
`WEBC_GEO_DB` overrides it. The geo database migrations use the `geo/` prefix.

## DATABASE

Registration happens once at startup (`src/webc.c`):

* **Primary** (`DB_PRIMARY`): pooled, prepares layout/schema, read-write
  default, prefix `""`. On schema mismatch: `DB_MISMATCH_REBUILD_BACKUP` when
  `WEBC_ALLOW_REBUILD` is truthy, else `DB_MISMATCH_ABORT`. Seeder runs
  baseline (and demo when `WEBC_DEMO`).
* **Geo** (`DB_GEO`): pooled, no layout preparation, default read-only,
  prefix `"geo/"`, always `DB_MISMATCH_ABORT`, seeder loads geo data.

Migrations live under `migrations/<NNNN_name>/` with dialect-specific SQL
(e.g. `sqlite3.sql`, `mysql.sql`). The bootstrap transaction applies pending
migrations, records them, then seeds. When `WEBC_ALLOW_REBUILD` is set and the
primary schema mismatches, the SQLite file is backed up and rebuilt from
scratch (SQLite-only rebuild path); otherwise startup aborts with diagnostics.
Enable `--debug=sql` to see applied statements.

C DB API (`src/db/db.h`):

```c
Db_Spec spec = {
    .name = "primary",
    .dsn = "~/sqlite3/webc_c/db",
    .default_sql = NULL,
    .mig_prefix = "",
    .pooled = true,
    .prepare_layout = true,
    .default_access = DB_ACCESS_RW,
    .on_mismatch = DB_MISMATCH_ABORT,
    .seed = seed_cb,
};
Db_Id id = db_register(&spec);

db_t *db = db_acquire(DB_PRIMARY);                   // default access
db_t *ro = db_acquire_mode(DB_GEO, DB_ACCESS_RW);    // override access
db_t *x  = db_acquire_spec(DB_PRIMARY, DB_ACCESS_RO);
db_release(db);

bool ok = db_with_txn(db, txn_callback, ctx);
```

`DB_POOL_SIZE` is `8` handles per store. `DB_ACCESS_RO` rejects writes, DDL,
and transaction start. Statements are prepared with `sql_prepare`,
bound with helpers such as `SQL_SV(sv)`, `SQL_I(value)`, `SQL_NIL`, stepped
with `sql_step`/`sql_final_step`, and finalized with `sql_finalize`.

## REQUEST PIPELINE

1. `i18n_begin(sc)` selects the request locale (`webc_lang`, query, or
   `Accept-Language` fallback) before any page renders.
2. `auth_gate(sc)` applies to staff-only prefixes:
   `/pos`, `/dashboard`, `/reports`. Without a live session cookie
   (`webc_sid`) the request is redirected to `/login?next=<encoded original URI>`.
   Static assets, storefront, auth pages, and public API routes are not gated.
3. `perm_gate(sc)` checks the signed-in user's role permissions for the URI
   prefix. A missing permission renders a styled HTML `403 Access restricted`
   page (role and required permission are shown). `/dashboard` skips this gate
   and dispatches within its own workspace.
4. Route matching runs in table order over exact, prefix, and id-action routes
   (`/<prefix>/<id><suffix>`). Method must match when the route declares one.
   Unmatched requests render a styled `404`.

Page-level RBAC map (first matching prefix wins):

| Prefix | Required permission |
| --- | --- |
| `/pos/products`, `/pos/categories`, `/pos/variants`, `/pos/product_images` | `SD.PRODUCT.MGMT` |
| `/pos/orders`, `/pos/sale`, `/pos/shifts`, `/pos/customers`, `/pos/order_items`, `/pos/payments`, `/pos/customer_interactions` | `SD.SELL` |
| `/pos/finance` | `SD.FINANCE` |
| `/pos/users`, `/pos/staff`, `/pos/org`, `/pos/roles`, `/pos/permissions`, `/pos/role_members`, `/pos/role_permissions`, `/pos/user_roles` | `SD.USER.MGMT` |
| `/pos/stocks`, `/pos/receive`, `/pos/ledger` | `SD.STOCK.ADJUST` |
| `/pos/translations`, `/pos/geo`, `/pos/provinces`, `/pos/districts`, `/pos/communes`, `/pos/villages`, `/pos/dictionaries`, `/pos/i18n`, `/pos/config` | `SD.SETTINGS` |
| `/pos/alerts`, `/pos/audit` | `SD.AUDIT` |
| `/reports` | `SD.REPORT.VIEW` |

Redirect safety: `http_redirect_target()` and login `next` accept only
same-site absolute paths starting with a single `/` (not `//`, not `/\`,
no control characters). A non-ADMIN (CUSTOMER) session with a crafted staff
target (`/dashboard`, `/pos/*`, `/reports/*`) is redirected to `/` after login.

## HTTP INTERFACE

Error responses use a styled HTML page with the status code
(`serve_error(sc, status)`). JSON success uses `{"ok":true}` (`serve_ok`).
Redirects use `303 See Other` unless noted.

### Static assets

* `/css/output.css` → `./css/output.css` (`text/css; charset=utf-8`)
* `/js/*` → `./js/*` (`text/javascript; charset=utf-8`)
* `/resource/*` → `./resource/*`; MIME by extension: `.png`, `.jpg`, `.svg`,
  `.css`, `.js`, `.html`, `.webp`, `.gif`, else `application/octet-stream`
* `/favicon.ico` → `resource/image/user1.png` (`image/png`)
* Any URI with a `..` path segment returns `404` (path traversal guard).

### Storefront

#### `GET /`

Product listing. Query params: `q` (search, truncated to 100 chars),
`cat` (category id), `page` (1-based, 12 products per page). Renders category
chips, product cards with price, stock, and primary image.

#### `GET /product/<id>`

Product detail: price, currency, category, total stock, average rating/star
histogram, reviews, and sold count. Missing/deleted product → `404`. Logs a
`VIEW` activity row (anonymous visitors identified by the `webc_vid` device
cookie).

#### `POST /product/<id>/review`

Create a review or reply. Requires a signed-in session (otherwise redirects to
login). Form fields:

| Field | Rule |
| --- | --- |
| `body` | non-empty, at most `SHOP_REVIEW_MAX`, must contain non-whitespace |
| `parent_id` | optional; must be a live review of this product; replies to a reply flatten to the root |
| `rating` | optional rating for root reviews (validated integer range) |

Responses: blank body / bad parent / bad rating → `400`; duplicate root review
by the same user → `409`; success → `303` back to `/product/<id>`.

```sh
curl -i -b cookies.txt -X POST \
  -d 'body=Great product&rating=5' \
  http://127.0.0.1:8080/product/P0001/review
```

#### `POST /review/<id>/like`

Requires login; toggles the viewer's like on a live review and redirects `303`
back to the product page. Unknown review → `404`.

#### Cart

Cart state lives in the `webc_cart` cookie formatted as `id:qty,id:qty,...`
(max 999 per line, max 64 lines). Prices/stock are re-resolved from the DB.

| Route | Method | Fields | Behaviour |
| --- | --- | --- | --- |
| `/cart` | GET | — | Cart page with live lines and totals |
| `/cart/add` | POST | `product_id`, `qty`, optional `redirect` | add/increment; `303` to `/cart` or validated redirect |
| `/cart/buynow` | POST | `product_id`, `qty`, optional `redirect` | replace cart with one line; `303` to `/checkout` |
| `/cart/update` | POST | `product_id`, `qty`, optional `redirect` | set qty; qty `< 1` removes; `303` to `/cart` |
| `/cart/remove` | POST | `product_id`, optional `redirect` | remove line; `303` to `/cart` |

`redirect` must pass same-site absolute-path validation or it is ignored.

#### `GET /checkout`, `POST /checkout`

GET renders the checkout form for live cart lines (empty cart still renders).
POST fields: `name`, `phone`, `address`, `note`.

* Live cart required; if all lines are stale/invalid → `303 /cart`.
* `name` non-empty, `phone` at least 6 chars, `address` non-empty; otherwise
  checkout page re-renders with an error message (`200`).
* Mixed currencies in one cart are rejected with a visible error.
* On success an order is created transactionally (stock ledger, COGS,
  customer reuse/create by phone, org/staff resolved deterministically) and
  the client is redirected `303` to `/order/<id>`.

#### `GET /order/<id>`

Order receipt page (number, items, totals, delivery status). Unknown/deleted
order → `404`.

### Authentication and accounts

#### `GET /login`, `POST /login`

Login form accepts `username` (username or email), `password`, and optional
`next`. Default `next` is `/dashboard`; unsafe values are replaced with
`/dashboard`. On failure (missing fields or invalid credentials) the page
re-renders with an error and HTTP `200`. On success a session is minted, the
`webc_sid` cookie is set (7 days), and the response is `303` to `next`, except
CUSTOMER accounts requesting a staff area are sent to `/`.

#### `GET /signup`, `POST /signup`

Public signup. Fields: `first_name`, `last_name`, `username`, `phone`, `email`,
`password` (minimum 6 characters). All fields required; errors re-render the
form with `200`.

Phone logic: if a user with that phone has an empty `password_hash`, that
guest-checkout row is claimed (name/username/email/password filled in). If the
phone already has a password hash, signup is rejected. Username and email must
be free (excluding the claimed row). Success mints a session, sets `webc_sid`,
and redirects `303` to `/`.

#### `GET|POST /logout`

Destroys the current session and clears the session cookie.

#### `GET /accounts`, `POST /switch`

`/accounts` lists accounts signed in on this browser (multi-session group).
`POST /switch` fields: `sid` (target session), `next` (validated), optional
`op=remove` to drop a stored session from the browser group. Responds `303` to
the target/next location.

#### `GET /account`

Customer self-service dashboard: profile form, password form, order history.
Requires a session; otherwise redirects to `/login?next=/account`.

#### `POST /account/update`

Fields: `first_name`, `last_name`, `username`, `email`, `phone`, `gender`,
`village_id`, `profile_pic` (multipart file). Missing required name/username
re-renders with an error; duplicate username/email/phone or invalid village are
rejected with an error (`200`). Non-empty fields overwrite; empty optional
fields keep stored values.

Image upload on `profile_pic`: `413` when too large, `400` when not an image or
when sent as text instead of a file, `500` on storage failure. Success saves
the path and redirects `303 /account`.

#### `POST /account/password`

Fields: `current_password` (or `old_password`), `new_password` (>= 6),
`confirm_password` (must match when supplied). Wrong current password or
validation failure re-renders with an error; success updates the salted hash
and redirects `303 /account`.

#### `POST /account/delete`

Field: `password` (or `current_password`). Verifies password, soft-deletes the
user, deletes sessions, and logs out. Wrong password re-renders with an error.

### Language, version, public demo CRUD, notes API

#### `GET /lang`

Query: `code` (validated language code) and `back` (validated same-site path).
Sets the `webc_lang` cookie and redirects `303` to `back` (default `/`).

#### `GET /version`

Renders the build timestamp page.

#### `/people`, `/users`, `/notes`

Master-detail UI pages built on the generic CRUD contract:

* `/people` — users master with child `notes_demo` tab.
* `/users` — GET list; POST `/users/create`, `/users/<id>/update`,
  `/users/<id>/delete`; GET `/users/<id>/edit`. Fields: `first_name`,
  `last_name`, `username`, `email`, `phone`, `profile_pic` (optional upload).
* `/notes` — GET list; POST `/notes/create`, `/notes/<id>/update`,
  `/notes/<id>/delete`; GET `/notes/<id>/edit`. Fields: `title`, `body`.

#### `GET|POST|PUT|DELETE /api/notes`

Method-dispatched JSON endpoint (body parsed as JSON object):

* `GET` → JSON array of notes, each `{id,title,created_at,body}`.
* `POST` — requires JSON string fields `title` and `body`; invalid JSON or
  missing fields → `400`; returns `{"ok":true}`.
* `PUT` — requires `id`, `title`, `body`; missing/invalid → `400`; returns
  `{"ok":true}`.
* `DELETE` — requires `id`; missing → `400`; returns `{"ok":true}`.
* Any other method → `405`.

```sh
curl -s http://127.0.0.1:8080/api/notes
curl -s -X POST -H 'Content-Type: application/json' \
  -d '{"title":"Hello","body":"World"}' http://127.0.0.1:8080/api/notes
curl -s -X PUT -H 'Content-Type: application/json' \
  -d '{"id":"1","title":"Hi","body":"Again"}' http://127.0.0.1:8080/api/notes
curl -s -X DELETE -H 'Content-Type: application/json' \
  -d '{"id":"1"}' http://127.0.0.1:8080/api/notes
```

#### Geo admin and options

* `/pos/provinces`, `/pos/districts`, `/pos/communes` — full master CRUD:
  GET list, POST `/create`, `/update`, `/delete`, `/restore` on `/<id>`.
* `/pos/villages` — GET-only read-only master.
* `/pos/geo` — read-only geo workspace page.
* `GET /geo/villages?commune=<id>` — returns an HTML fragment of
  `<option>` elements for villages in that commune (live rows, sorted by
  `name_kh`). Missing or overlong (`> 32` chars) `commune` returns `200` with
  an empty body. DB errors return `500`.

### POS workspace routes

All `/pos/*` routes require a staff session via `auth_gate` and the permission
listed in the RBAC map. Master-detail lists support the shared CRUD contract
below.

#### Full master CRUD (GET list; POST `/create`, `/<id>/update`, `/<id>/delete`, `/<id>/restore`)

| Base path | Table | Notes |
| --- | --- | --- |
| `/pos/users` | `users` | avatar cell, FK/tabs to roles, orders; optional `profile_pic` upload |
| `/pos/categories` | `categories` | product category FK |
| `/pos/products` | `products` | catalog master; child tabs for variants, images, stocks, ledger, order items, reviews |
| `/pos/stocks` | `inventory_stocks` | quantity kept authoritative via ledger; `create` inserts 0 then adjusts via ledger form |
| `/pos/orders` | `orders` | order master; children items, payments, deliveries, interactions |
| `/pos/shifts` | `shifts` | GET list + create + update only |
| `/pos/deliveries` | `deliveries` | delivery master |
| `/pos/customers` | `customers` | customer master; users child |
| `/pos/staff` | `staff` | staff master |
| `/pos/org` | `org_units` | org units; users child |
| `/pos/roles` | `roles` | role master; permissions/members tabs |
| `/pos/permissions` | `permissions` | permission code master |
| `/pos/i18n` | `languages` | language master |
| `/pos/config` | `system_configs` | typed configuration values |
| `/pos/alerts` | `system_alerts` | soft-delete; `?unread` flag filters `is_seen = 0` |
| `/pos/provinces`, `/pos/districts`, `/pos/communes` | geo tables | `SD.SETTINGS`; full CRUD |

#### Create-only

* `/pos/dictionaries` — GET list + POST `/pos/dictionaries/create` only.
  Fields: `category`, `code`, `label`, optional `sort_order`.

#### Child write-only routes (create + update/delete/restore)

Child forms carry their FK and a `redirect` back to the parent page; there is
no standalone list route for them.

| Base | Fields / purpose |
| --- | --- |
| `/pos/variants` | product variants (`product_id`, SKU, price delta, options) |
| `/pos/product_images` | product images (`product_id`, image, sort order) |
| `/pos/stock_ledger` → `/pos/ledger/create` only | ledger delta: updates both `stock_ledger` and `inventory_stocks`; `created_by` defaults to signed-in user or first user |
| `/pos/order_items` | order line items |
| `/pos/payments` | create + update |
| `/pos/customer_interactions` | CRM notes/interactions |
| `/pos/user_roles` | user↔role links |
| `/pos/role_permissions` | role↔permission links |
| `/pos/role_members` | role membership rows |
| `/pos/translations` | translation entries |

#### Read-only views

* `GET /pos/audit` — read-only audit log master (`audit_logs`), soft-delete
  aware, with badge/diff columns; never writable.
* `GET /pos/finance` — read-only finance workspace linking to statements and
  periods.
* `GET /pos/villages` — read-only village list.
* `GET /pos/geo` — read-only geo workspace.

#### In-store sale: `GET|POST /pos/sale`

The POST requires the session to have both `staff_id` and `org_unit_id`;
otherwise the page re-renders with "This account can't record a sale" and no
order is created.

Form lines: `line{i}_item` = product id `pid` or `pid:variant_id`, and
`line{i}_qty` (decimal quantity, rounded to milli-units, minimum 1.000).
Indices may have gaps (removed UI rows). Prices and costs always come from the
database; all lines must share one currency (`KHR` or `USD`). An empty sale
re-renders with "Add at least one product." Success creates the order and
redirects `303 /pos/orders`. Stock movement, COGS, and ledger rows are written
in one transaction.

```sh
curl -i -b staff_cookies.txt -X POST \
  -d 'line0_item=P0001:&line0_qty=2' \
  http://127.0.0.1:8080/pos/sale
```

#### GRN receiving (dev-only): `GET /pos/receive`, `POST /pos/receive/<po>/confirm`

Registered only when `WEBC_DEV` is truthy; otherwise `404` and no sidebar
entry. The confirm form posts `recv_<item_id>` in milli-units. Closed PO or
over-receipt → `400`. Success updates receipts, ledger, and stock and
redirects `303` back to the receive page.

#### Finance periods: `GET /pos/finance/periods`, `POST /pos/finance/periods/<id>/lock`

Lists fiscal periods. Locking a period: unknown id → `404`; authenticated
session required (`401` if missing); a period containing `DRAFT` journal
entries → `400`; already `LOCKED` is idempotent `303`; success sets `LOCKED`
in a transaction and redirects `303 /pos/finance/periods`.

### Reports

#### `GET /reports`

Index of available reports with links to each format.

#### `GET /reports/<id>.<ext>`

`<ext>` is `html`, `pdf`, or `docx`; any other extension, invalid id charset,
traversal, or unknown report → `404`.

Query params:

* `from=YYYY-MM-DD`, `to=YYYY-MM-DD` — inclusive range; both must be valid
  dates, `from <= to`. Defaults: `to` = today, `from` = first day of `to`'s
  month. Reversed, malformed, or wrong-length values → `400`.
* `period=<bucket>` — validated against the report's bucket whitelist (the
  selected column name is substituted only from the whitelist). Unknown period
  → `400`.
* `raw=1` on `.html` — returns the bare print document used inside the A4
  preview iframe (without the app chrome).

HTML is rendered live. PDF/DOCX are produced by converting the report HTML
through headless LibreOffice (`soffice`); a failed/timed-out conversion returns
`502`. Binary results are sent with `Content-Disposition: attachment` as
`<id>.pdf` or `<id>.docx`.

Registered report IDs:

```text
sales_summary       daily_orders          low_stock
product_ranking     trial_balance         income_statement
balance_sheet       ar_aging              ap_aging
budget_vs_actual    payroll_run           stock_flow
stock_value         stock_reconciliation
```

```sh
curl -s 'http://127.0.0.1:8080/reports/sales_summary.html?from=2026-01-01&to=2026-01-31'
curl -sJ 'http://127.0.0.1:8080/reports/trial_balance.pdf' -o trial_balance.pdf
curl -s 'http://127.0.0.1:8080/reports/low_stock.html?raw=1'
```

### Stock CSV: export, movements, import

All under `/pos/stocks`, gated by `SD.STOCK.ADJUST`.

#### `GET /pos/stocks/export.csv`

Downloads an attachment `stocks.csv` with pinned header:

```csv
org_unit_id,sku,name,variant_id,quantity_milli,min_threshold_milli,max_threshold_milli,fifo_value_khr
```

Each export is recorded in the export log.

#### `GET /pos/stocks/movements.csv?from=&to=`

Movement ledger export as attachment `stock_movements.csv`. Both dates, when
present, must be `YYYY-MM-DD` (length 10); otherwise `400`. Header/columns
cover created time, stock id, SKU, reference type/id, qty change, balance
after, unit cost KHR, total cost KHR, creator, note. Exports are logged.

#### `POST /pos/stocks/import`

Multipart upload with field `csv` (file). Two-phase maker/checker:

1. **Maker uploads/stages** — validates all rows first; any hard validation
   error returns `400` with a rejection table and writes nothing. Limit: 1024
   data rows. Required headers: `sku` and `quantity_milli`; optional
   `org_unit_id`, `variant_id` (UTF-8 BOM is stripped). Missing user/session
   identity → `403`. Staging stores the file hash/payload in `import_batches`
   and redirects `302` to `/pos/stocks/import?batch=<id>`.
2. **Preview** — `GET /pos/stocks/import?batch=<id>` shows the frozen payload,
   validation preview, approve/reject forms, and receipt link.
3. **Checker approves** — `POST /pos/stocks/import/apply` with `batch`.
   A maker may not approve their own batch (`403`, separation of duties).
   A non-pending batch returns `400` (or `403` when the caller is the maker).
   On success rows are applied in a transaction (ledger movement per row,
   batch marked `applied`, checker recorded) and the response is a `302` to
   the receipt.
4. **Checker rejects** — `POST /pos/stocks/import/reject` with `batch`.
   Same self-approval `403` and non-pending `400` rules; batch becomes
   rejected and redirects `302` to the receipt.
5. **Receipt** — `GET /pos/stocks/import/receipt?batch=<id>` shows the signed
   outcome (status, maker/checker, rows applied).

```sh
curl -i -b staff.txt -F 'csv=@stock.csv' \
  http://127.0.0.1:8080/pos/stocks/import
# → Location: /pos/stocks/import?batch=B-...

curl -i -b checker.txt -d 'batch=B-...' \
  http://127.0.0.1:8080/pos/stocks/import/apply
```

* `GET /pos/stocks/provenance` — read-only provenance page for stock batches.

### Dashboard

`GET /dashboard` — staff landing workspace with role-appropriate cards,
finance charts, and navigation. Requires a staff session (auth gate), but is
not subjected to the prefix permission table; its workspace adapts to the
signed-in role.

## GENERIC MASTER-CHILD CRUD CONTRACT

`serve_master_child(sc, &config)` powers `/people`, most `/pos/*` masters, and
their child tabs. It renders the list (or fragment), create/edit forms, query
controls, and soft-delete/restore lifecycle.

### Query parameters

| Param | Meaning |
| --- | --- |
| `page` | 1-based page number (default 1) |
| `per_page` | page size (global; saved to `webc_per_page` cookie) |
| `<page_key>` / `<per_key>` | custom keys when the master config overrides them |
| `q` | free-text search |
| `qcol` | column to apply `q` to |
| `q_<col>` | per-column filter |
| `deleted=1` | show soft-deleted rows (restore view) |
| `nojs=1` | request non-JS behavior where scripts are optional |
| `fragment=1` | return only the rows/tbody HTML fragment for AJAX updates |
| flag params (e.g. `unread`) | configured `flag_params`/`flag_where` filters |

Defaults: `PAGE_DEFAULT_PER_PAGE=20`, `PAGE_MAX_PER_PAGE=500`; out-of-range
values clamp to defaults/limits. `page_href()` preserves other query params
while replacing page keys and encodes unsafe attribute characters.

### Writes and soft delete

* Create: `POST <crud_path>/create`
* Update: `POST <crud_path>/<id>/update`
* Delete: `POST <crud_path>/<id>/delete` — soft delete (`deleted_at`), with
  cascade helpers for configured child tabs
* Restore: `POST <crud_path>/<id>/restore`
* Edit form: `GET <crud_path>/<id>/edit` when the master is not read-only

Writes validate required fields and redirect back via a validated `redirect`
field (same-site absolute path) or the master page. Failed validation returns
`400`; invalid/unknown id returns `404`.

### `MD_MasterConfig` and column descriptors

```c
MD_Columns md_example_columns = MD_COLS_INIT(
    MD_FIELD("name", "Name", COL_TYPE_TEXT),
    MD_FK("category_id", "Category", "categories", "name",
          COL_TYPE_FK_SELECT | MD_COL_NULLABLE),
    MD_STACK("Status",
        MD_FIELD("is_active", "Active", COL_TYPE_TEXT),
        MD_CHOICE("state", "State",
                  ((const char*[]){"DRAFT", "OPEN", NULL}),
                  COL_TYPE_TEXT | MD_COL_CHECKBOX)),
    MD_BADGE("Severity",
        MD_FIELD("severity", "Severity", COL_TYPE_TEXT)),
    MD_AVATAR("User",
        MD_FIELD("profile_pic", "Picture", COL_TYPE_IMG | MD_COL_NULLABLE),
        MD_FIELD("username", "Username", COL_TYPE_TEXT)),
    MD_ACTIVITY("History",
        MD_FIELD("created_at", "Created", COL_TYPE_DATE | MD_COL_COMPUTED)),
    MD_DIFF("Before / After",
        MD_FIELD("old_values", "Before", COL_TYPE_TEXTAREA | MD_COL_NULLABLE),
        MD_FIELD("new_values", "After", COL_TYPE_TEXTAREA | MD_COL_NULLABLE))
);

MD_ChildTab children[] = {{
    .table     = "child_table",
    .page_name = "children",
    .title     = "Children",
    .fk_column = "parent_id",
    .id_column = "id",
    .crud_path = "/pos/children",
    .cols      = md_child_columns,
}};

MD_MasterConfig config = {
    .table          = "parent_table",
    .title          = "Parents",
    .id_column      = "id",
    .crud_path      = "/pos/parents",
    .cols           = md_example_columns,
    .children       = children,
    .children_count = ARRAY_LEN(children),
    .soft_delete    = 1,
    .read_only      = 0,
    .flag_params    = (const char *const[]){ "unread", NULL },
    .flag_where     = (const char *const[]){ "is_seen = 0", NULL },
};

serve_master_child(sc, &config);
```

Available helpers/macros: `MD_FIELD`, `MD_FK`, `MD_FK_CHAIN`/`MD_CHAIN`,
`MD_CHOICE` + `MD_INPUT_SELECT`, `MD_STACK`, `MD_AVATAR`, `MD_ACTIVITY`,
`MD_BADGE`, `MD_DIFF`, `MD_COLS`/`MD_COLS_INIT`, plus cascade helpers
`md_soft_delete_cascade`, `md_restore_cascade`, and `md_cascade_json`.
Column flags include `COL_TYPE_TEXT`, `COL_TYPE_TEXTAREA`, `COL_TYPE_DATE`,
`COL_TYPE_IMG`, `COL_TYPE_FK_SELECT`, `MD_COL_NULLABLE`, `MD_COL_CHECKBOX`,
`MD_COL_COMPUTED`, and grid flags.

## TEMPLATE LANGUAGE

Templates are HTML files under `display/**/*.h.tt`, compiled by `tt` into C
headers `build/h_to_html/**/*.h` (included directly by handlers). Inside a
template, `<c>…</c>` blocks contain C expressions/statements evaluated at
render time with the host's local variables in scope; the surrounding literal
HTML is emitted as static chunks. Loops and conditionals use C control flow:

```html
<h1><c>STR(page_title)</c></h1>
<c>for (size_t i = 0; i < rows.count; ++i) {</c>
  <tr class="<c>CLS(i % 2 ? "odd" : "even")</c>">
    <td><c>ESCAPED(rows.items[i].name)</c></td>
    <td><c>INT(rows.items[i].qty)</c></td>
  </tr>
<c>}</c>
<a class="<c>NAV_ACTIVE("/pos/products")</c>" href="/pos/products">Products</a>
<c>OUT(CURRENT_PATH)</c>
<c>OUT(PAGE_TITLE)</c>
```

Emit macros from `tpl_emit.h`:

* `OUT(value)` — raw output (caller responsible for safety)
* `STR(sv_or_cstr)` — escaped string output
* `INT(number)` — formatted integer output
* `ESCAPED(value)` — HTML-escaped output
* `CLS(expr)` — class attribute helper
* `NAV_ACTIVE(path)` — active navigation class for `current_path`
* `CURRENT_PATH` / `PAGE_TITLE` — page metadata from `PAGE_BEGIN`

`PAGE_BEGIN(sc, title, route)` opens the page shell (header/sidebar) and
`PAGE_END(sc)` appends the footer. `render_page_shell(sc, title, content)`
renders a standalone shell for error/restriction pages. Template compile can
be traced with `--debug=template` / `TT_DEBUG`; debug also maps generated chunks
back to template lines.

## C API REFERENCE

### Router and context

Register routes with `route_new`-style entries or the `route_initialize()`
table. Handler signature: `void handler(Serve_Context *sc)`. `Serve_Context`
carries method, URI, query string, headers, cookies, raw request body
(`sc->request`), parsed body/response builder (`sc->body`), and the parsed
route id (`sc->route_id`, with `kind` `ID_NONE`/`ID_INT`/`ID_TEXT` and `raw`).

Route kinds:

* `ROUTE_EXACT` — URI equals prefix.
* `ROUTE_PREFIX` — URI starts with prefix (static assets, `/reports/`).
* `ROUTE_ID_ACTION` — matches `<prefix><id><suffix>` where `<id>` has no `/`;
  `route_id_parse` classifies all-digit ids as `ID_INT`, others `ID_TEXT`.

Response helpers (`src/http/utils.h`):

```c
http_render_response(sc, 200, "text/html", html_sv);
http_render_response(sc, 200, "application/json", json_sv);
http_render_response_attachment(sc, "text/csv; charset=utf-8",
                                "stocks.csv", csv_sv);
http_render_redirect(sc, 303, "/pos/orders");
serve_error(sc, 404);              // styled HTML error page
serve_ok(sc);                      // {"ok":true} JSON
```

Request helpers: `http_req_header`, `http_cookie_find`, `http_set_cookie`,
`form_find`, `form_text`, `form_get` (text vs file fields), `json_find_string`,
`http_redirect_target` (validated same-site path), `serve_resource(path, mime)`.
`serve_error` pages include no-store/no-cache headers.

### Rendering page chrome

`render_page_header(sb, title, current_path)` /
`render_page_footer(sb)` build the standard layout; `render_page_shell(sc,
title, content_sv)` wraps a content string. Templates compiled from
`display/` are included as headers at the handler site.

### Forms

`form_find`/`form_text(req, body, key)` read `application/x-www-form-urlencoded`
fields from the query first then the body as appropriate. `form_get` returns a
`Form_Field` with `kind` `FIELD_TEXT` or `FIELD_FILE`, enabling multipart
upload handling via `save_uploaded_image`. `json_find_string` extracts JSON
string values for `/api/notes`.

## ERRORS AND DEBUGGING CASES

### Startup and build

| Symptom | Cause / fix |
| --- | --- |
| `./build.sh` fails compiling `nob` | Install `build-essential` (`cc`, headers); check compiler errors. |
| `tt` compile error with template line | Run `./build/bin/nob --debug=template` or `TT_DEBUG=all ./build/bin/nob`; the debug chunk maps to the `.h.tt` source. |
| `dev: port 8080 is already in use` | Another process (or an old server) owns the port; free it or use `webc serve 9000`. |
| `dev: build failed waiting for the next change...` | Build output above shows the compiler error; fix the source and save to trigger retry. |
| `dev` refuses to run | Platform is Windows (no `fork`/`waitpid` watcher); use `webc serve`. |
| `ERROR: unknown command 'x'` | Check `webc help`; commands are `serve`, `dev`, `seed`, `help`, `version`. |
| No output from debug flags | Confirm the topic is enabled (`--debug=all` or `WEBC_DEBUG=1`); child processes inherit exported spec. |

### Database

| Symptom | Cause / fix |
| --- | --- |
| "no database configured" / DB unavailable | No DSN resolved or path unwritable. Set `WEBC_DB` (or `WEBC_CONNECTION_STRING`), create the parent directory, and ensure `HOME` is set for `~/...` paths. |
| Schema mismatch abort at startup | DB file schema differs from migrations. Back it up and set `WEBC_ALLOW_REBUILD=1` (SQLite rebuilds after backup) or delete/recreate the dev DB. `--debug=sql` shows migration steps. |
| Geo routes / villages fail | Geo DB missing or migration mismatch. Ensure `<primary dir>/geo.db` exists and is writable, or set `WEBC_GEO_DB`; `webc seed` seeds geo. |
| Write fails on geo DB | Geo defaults to `DB_ACCESS_RO`; handlers needing writes must call `db_acquire_mode(DB_GEO, DB_ACCESS_RW)`. |
| `mysql:` DSN ignored/unsupported | Rebuild with MariaDB client dev libs so `WEBC_HAVE_MARIADB` is set; `mysql_test.py` skips without it. |
| Startup hangs on migration | Enable `WEBC_TRACE_MIGRATION_QUERIES=1` and `--debug=sql`; check write locks or a foreign process holding the SQLite file. |

### HTTP statuses

| Status | Typical route / trigger |
| --- | --- |
| `400` | Validation failure: blank review body, bad `parent_id`/rating, malformed/reversed report `from`/`to`/`period`, bad CSV headers/rows, apply/reject non-pending batch, invalid fiscal lock (draft period), invalid upload type, missing JSON fields, invalid `commune` overlong handled as empty 200. |
| `401` | Finance period lock when no authenticated session (`serve_error 401`). |
| `403` | Page permission missing (styled page showing role + required permission); stock CSV upload without user identity; maker trying to approve/reject their own batch. |
| `404` | Unknown route, deleted/missing product/order/review, unknown report or unsupported extension, traversal URI, dev-only `/pos/receive*` in non-dev, unknown fiscal period, unknown edit id. |
| `405` | `/api/notes` with method other than GET/POST/PUT/DELETE. |
| `409` | Duplicate root product review by the same user. |
| `413` | Uploaded image exceeds size limit. |
| `500` | DB unavailable, query/prepare failure, upload storage error, report HTML build failure. |
| `502` | LibreOffice (`soffice`) PDF/DOCX conversion failed or timed out (logged by server). |
| `303` | Successful form POSTs (login, signup, cart, checkout, account, sale, lock, receiving, batch redirect, redirects on updates). |
| `302` | Stock CSV staging and apply/reject redirects to preview/receipt. |

### Common runtime cases

* **Login bounces to `/` instead of requested page** — CUSTOMER sessions cannot
  open staff areas; targets under `/dashboard`, `/pos`, `/reports` are rewritten
  to `/`. Staff (ADMIN) sessions honor the validated `next`.
* **Cart line disappears or quantity resets** — the product/variant was
  deleted, out of stock, or cart cookie exceeded 64 lines/999 qty. Checkout
  with no live lines redirects to `/cart`.
* **Checkout shows "mixed currency" error** — one order must use a single
  currency; remove the conflicting product.
* **Review returns `400`/`409`** — ensure a non-blank `body`, a valid rating
  for a root review, and that you haven't already reviewed the product as a
  root review; `parent_id` must belong to the same product.
* **`/reports/*.pdf` or `.docx` returns `502`** — install headless LibreOffice
  (`soffice`) and check the server log; HTML reports still work without it.
* **CSV import `400`** — check header names (`sku`, `quantity_milli`, optional
  `org_unit_id`, `variant_id`), row count (<= 1024), numeric quantities, known
  SKU, and org unit presence. Unresolved rows are listed in the rejection table.
* **CSV import `403` on apply/reject** — the checker must differ from the
  maker; log in as a second user with `SD.STOCK.ADJUST`.
* **Missing translation shown literally as `missing: key`** — add the key to
  `translations` via `/pos/translations` or the seed; `tr()` warns once per
  process and falls back to the literal/fallback string. Trace with
  `--debug=tr`.
* **Fiscal period lock `400`** — journal entries in `DRAFT` status exist in the
  period; post/approve them first. Locking an already locked period is a
  no-op `303`.
* **Redirect/`next` seems ignored** — only same-site absolute paths (`/foo`,
  not `//host`, not `/\`, no control chars) are accepted; anything else falls
  back to the default destination.
* **`/version` differs from current time** — it shows the compiled
  `WEBC_BUILD_TIME` from `nob`; rebuild to refresh.
* **Template change not visible** — run `./build/bin/nob` (or use `webc dev`),
  and remember `css/output.css` is skipped by the watcher hash.

## TESTING

`test/run.sh` creates an isolated throwaway `HOME`/`WEBC_DB`, builds unless
`SKIP_BUILD=1`, and runs Python suites in order:

```sh
./test/run.sh
SKIP_BUILD=1 ./test/run.sh
WEBC_DEMO=1 SKIP_BUILD=1 ./test/run.sh
```

Suites include:

* `diag_test.py` — diagnostics/CLI/debug behavior
* `http_test.py` — HTTP server, routing, static files
* `pos_test.py` — POS workspace behaviors
* `shop_test.py` — storefront, cart, checkout, reviews
* `role_test.py` — auth/RBAC
* `crud_contract_test.py` — master-child CRUD contract
* `geo_cascade_test.py` — geo admin and village options
* `img_upload_test.py` — image upload validation
* `mysql_test.py` — skipped unless built with `WEBC_HAVE_MARIADB`
* `https_test.py` — skipped unless built with `WEBC_HAVE_OPENSSL`

`test/audit_test.py` exists but is not currently listed in `test/run.sh`.
Debug failures with `--debug=all` on the `webc serve` process and inspect its
stderr alongside suite output.

## FILES

```text
README.md                  this manual
build.sh                   build entry point
install                    clone/bootstrap helper
nob.c                      build script (compiles tt, templates, webc)
test/run.sh                test harness
src/webc.c                 CLI, env resolution, DB registration
src/http/serve.[ch]        coroutine server and Serve_Context
src/http/route.c           route table, request pipeline gates
src/http/utils.[ch]        response/redirect/cookie/form helpers
src/core/debug.[ch]        CLI/env debug session parser and logging
src/core/webc_template.h   CRUD macros (SERVE_READ/CREATE/UPDATE/DELETE …)
src/core/tpl_emit.h        template emit macros (OUT, STR, INT, ESCAPED…)
src/layout/master_child.[ch]  generic CRUD engine and macros
src/layout/paging.[ch]     paging/fragment query helpers
src/db/db.[ch], sql.h      DB stores, pool, transactions, SQL macros
src/auth/auth.c            login/signup/session/RBAC/accounts
src/shop/*.c               storefront, cart, checkout, reviews
src/pos/*.c                POS masters, sale, receive, finance, CSV, geo
src/report/report.[ch]     report registry, HTML/PDF/DOCX pipeline
src/i18n/i18n.[ch]         locale and translations
src/tt.c                   HTML template compiler
display/**/*.h.tt          templates
migrations/, seeds/        SQL migrations and seeds
wiki/                      deeper design documentation
test/                      Python test suites
```

## KNOWN LIMITATIONS

* **PostgreSQL** driver is a stub; only SQLite and (optionally) MySQL work.
* **MySQL** is optional and only active when built against MariaDB client
  libraries (`WEBC_HAVE_MARIADB`).
* **TLS** is optional via OpenSSL (`WEBC_HAVE_OPENSSL`); tests skip otherwise.
* **`WEBC_ALLOW_REBUILD`** rebuild path is SQLite-only.
* **HTTP/1.1** server uses `Connection: close`; no keep-alive or chunked
  request bodies; one request per connection.
* **`dev` watcher** is POSIX-only (requires `fork`/`exec`/`waitpid`).
* **`src/crud/`** is compiled but has no callers; the active CRUD engine is
  `src/layout/master_child.c`.
* **Reports PDF/DOCX** require an external headless LibreOffice (`soffice`).
* **Dev-only receiving** (`/pos/receive*`) is registered only with `WEBC_DEV`.
* **Static `/js/*`** serves files from disk with a bundle fallback where
  configured; `css/output.css` is generated Tailwind output and not rebuilt by
  `nob` unless the Tailwind pipeline is run separately.

## SEE ALSO

* `wiki/architecture.md` — request flow, router, rendering, build pipeline
* `wiki/cli.md` — CLI, environment, debug flags
* `wiki/templates.md` — template compiler and emit semantics
* `wiki/database.md` — DB layer, migrations, seeding, pools
* `wiki/testing.md` — test harness and suites
* `src/http/route.c` — authoritative route registry
* `src/layout/master_child.h` — master-child configuration reference
