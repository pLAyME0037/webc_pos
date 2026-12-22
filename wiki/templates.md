# Templates

How HTML becomes a C function. This is the idea the whole project is built
around, so it is worth reading before touching any page code.

## The problem it solves

The two usual answers both cost something:

- **Interpret templates at runtime** — parse strings on every request, and
  maintain a second language that lives outside the compiler's reach.
- **Write HTML as C string literals** — unreadable at any size, and `\"`
  escaping everywhere.

webc does neither. A template is HTML with C islands in it. At build time `tt`
emits a header that is `#include`d **inside a function**, so the page becomes
straight-line compiled code. No engine ships in the binary.

## The format

Two delimiters:

| | |
|---|---|
| `<c>` | open a C island |
| `</c>` | close it |

Everything outside an island is literal HTML. Everything inside is C, copied
verbatim.

```
Build time: <c> STR(WEBC_BUILD_TIME); </c>
```

There is no escaping, no `{{ }}`, no filters and no expression grammar. If you
want a conditional, write `if`. If you want a loop, write `for`. The template
language *is* C, which means it is fully typed, has no surprises, and is
checked by the compiler like any other code.

## The compiler — `src/tt.c`

`tt` scans the template once, alternating HTML and C-island tokens until the
next `<c>` / `</c>` tag. It starts in HTML mode, so text before the first
`<c>` is literal HTML. Each token flips the mode.

`compile_byte_array` writes literal HTML as one hex-escaped `OUT(...)` call
with an explicit length, so the HTML never has to be scanned or re-parsed at
runtime and embedded NULs are impossible. Bytes are cast to `unsigned char`
before formatting, so UTF-8 emits `\xe2` rather than a signed-char
`\xffffffe2`.

### Source mapping for compiler errors

Every generated header wraps its body with:

```c
#include "src/core/tpl_emit.h"
...body...
#include "src/core/tpl_ungate.h"
```

These guardless headers push, define and pop the emit macros (`OUT`, `STR`,
`INT`, `ESCAPED`, `CLS`, `NAV_ACTIVE`, `CURRENT_PATH`) around each template,
so hosts only `#include` the generated file and never hand-roll a macro
gate. See `src/core/tpl_emit.h` / `tpl_ungate.h` for nesting semantics.

Around each C island, `tt` emits a `#line <orig_line> "<orig_path>"` directive
and pads the island's first line with `orig_col - 1` spaces (GCC/Clang count
columns in bytes for `#line`-mapped source). After the island it emits a
`#line <generated_line> "<generated_path>"` reset, so compiler diagnostics in
template C code point at the original `display/.../*.h.tt:line:col`, while
errors in generated `OUT(...)` lines still point at the generated header.
Multi-line islands keep the original line structure and subsequent lines
need no padding.

`tt` accepts debug switches (`--debug[=topics]`, `-d[=topics]`,
`--debug-session[=topics]`, `--no-debug`, and `TT_DEBUG`/`WEBC_DEBUG` env
vars). Debug traces go to **stderr only**, leaving stdout a valid generated
header. See [cli.md](cli.md#debug-sessions) for topics and webc integration.

## Output naming

`display/<path>/X.h.tt` → `build/h_to_html/<path>/X.h` (the `.tt` is stripped,
the directory layout is preserved):

```
display/user.h.tt              → build/h_to_html/user.h
display/layout/header.h.tt     → build/h_to_html/layout/header.h
display/component/pager_templates.h.tt → build/h_to_html/component/pager_templates.h
```

`nob.c` creates the parent directory and redirects `tt`'s stdout into the
target file.

## How it is consumed

The generated header is included **inside a function body**. The generated
header itself opens and closes the emit macros through `tpl_emit.h` /
`tpl_ungate.h`, so the host only provides a local `sb` (a `String_Builder *`)
and includes the file:

```c
void render_version_page(Serve_Context *sc) {
    String_Builder *sb = &sc->body;
    render_page_header(sb, "Version", "/version");
#include "build/h_to_html/version.h"
    render_page_footer(sb);
}
```

Every `OUT(...)` in the generated file appends to this function's `sb`. That
single trick is what lets a flat file of HTML run as ordinary code with access
to local variables.

### The macro vocabulary

Defined for every template by `src/core/tpl_emit.h` (hosts that also define
globals in `src/core/webc_template.h` keep their versions via push/pop):

| Macro | Expands to | Use |
|---|---|---|
| `OUT(buf, size)` | append raw bytes | emitted by `tt` for HTML |
| `STR(x)` | append, `NULL` → `""` | any string |
| `INT(x)` | `sb_appendf(sb, "%d", (x))` | numbers |
| `CLS(cond, t, f)` | append `t` or `f` | class toggles |
| `ESCAPED(x)` | `sb_append_html_escaped(sb, ...)` | **user data into HTML** |
| `NAV_ACTIVE(prefix)` | `strncmp(current_path, prefix, ...) == 0` | sidebar highlight |
| `PAGE_TITLE` / `CURRENT_PATH` | `page_title` / `current_path` | template locals |
| `PAGE_BEGIN(sc, title, route)` | declares `sb`, `page_title`, `current_path`; calls `render_page_header()` | page open |
| `PAGE_END(sc)` | `render_page_footer(&(sc)->body)` | page close |

Templates that need extra macros (`CELL`, `PAGE_TITLE`, ...) still define
those locally before including their generated shell fragment; the standard
seven emit macros come from `tpl_emit.h` and are restored on ungate.

> **`ESCAPED` is the one that matters for safety.** `STR` appends bytes as
> they are. Anything derived from the database or the request that lands in
> HTML goes through `ESCAPED`. `serve.c` also provides `sb_append_json_escaped`
> for the JSON API.

## Worked example

`display/version.h.tt`:

```html
<div>
    <h2 class="text-2xl font-bold ...">
        Version
    </h2>
    ...
        <p class="mt-2 text-sm ...">
            Build time: <c> STR(WEBC_BUILD_TIME); </c>
        </p>
    ...
</div>
```

`build/h_to_html/version.h` after `tt` is the `tpl_emit.h` include, the
hex-escaped `OUT(...)` HTML chunks, `#line` directives plus column padding
around each island, and the `tpl_ungate.h` include. Once
`render_version_page` compiles it is just the `OUT`/`STR` calls in order.

A richer island — a loop, from `display/user.h.tt`:

```
<c> for (size_t i = 0; i < users.count; ++i) { </c>
<tr class="hover:bg-gray-50 ...">
    <td class="px-6 py-4 ...">
        <c> STR(users.items[i].id) </c>
    </td>
</tr>
<c> } </c>
```

`users` is a local in the enclosing function. The generated header can see it
because it is textually inside the function — there is no context object, no
symbol table and no lookup at runtime.

## Composite Sub-Columns

Composite columns combine multiple table columns into a single `<td>` cell.
Instead of parallel arrays, a composite column is an `MD_Column` with child sub-columns (`subcols` array).

Construct composite columns with Pattern 2 macros:
- `MD_STACK(label, ...)`: vertical stack of sub-columns.
- `MD_AVATAR(label, ...)`: photo upload/initials, names, username, status.
- `MD_ACTIVITY(label, ...)`: created, updated, deleted timestamps.

Sub-columns inside a composite column support:
- `MD_FIELD(name, label, type, ...)`: text, number, date, or image fields.
- `MD_FK(name, label, table, where, ...)`: foreign key dropdowns with dynamic options.
- `MD_CHOICE(name, label, choices, ...)`: static dropdown lists.

Sub-columns define their own `.nullable` flag. Form generators render `<select>` or `<input>` with exact `required` attributes per sub-column.

## Fragment mode

`SERVE_READ` supports `?fragment=all`: the handler skips `PAGE_BEGIN`/
`PAGE_END` and emits only the body region. Templates are written with
`<c> if (!fragment) { </c>` guards around shell markup so the same file serves
both the full page and the bare pagination store that
`js/PaginationSwitcher.js` fetches to flip pages client-side.

## Client-side widgets — scripts and data attributes

Page scripts are plain files in `js/`, listed **explicitly** in
`display/layout/header.h.tt` (a `<script src="/js/...">` tag) and in the
`resources[]` array of `nob.c`'s `build_bundle()` — the bundle is a fixed
list, not a glob, so a new script needs both lines or it never ships.
Widgets attach to markup through `data-*` hooks, never through generated
ids, so the same script wires every page:

| Script | Hook | What it does |
|---|---|---|
| `js/ImageUpload.js` | `[data-img-upload]` wrapper around a `type=file` input | img-icon chooser button, live circular preview (w-10 h-10 in master-child), canvas compression under the server's 2 MB upload cap (`MAX_UPLOAD_IMAGE_SIZE`), and a drag/zoom crop modal whose Apply writes a 512×512 file back into the input via `DataTransfer`. Used in `display/user*.h.tt` and across `master_child` for `COL_TYPE_IMG` and avatar composite cells on part 0. Previews existing photo on edit rows; re-arms on `md:swapped`. |
The crop/modal DOM is built by the script (not the template) so the two
templates carrying the field (`display/user.h.tt`, `display/user_edit.h.tt`)
hold only the wrapper markup. Tailwind v4 auto-scans `js/`, so classes in
script strings need no `@source` entry.

## When to template vs inline — the design rule

Not every line of markup earns a `.tt` file. The rule:

- **HTML driven by code state, or HTML you expect to modify → template.**
  Anything that changes with data, flags or input — forms with error
  banners, pages rendering DB rows, anything with a conditional or a loop —
  lives in `display/**/*.h.tt`. The auth pages
  (`display/auth/login|signup|accounts.h.tt`), the POS sale finder
  (`display/pos/sale.h.tt`) and every CRUD page are templates.
- **Mostly static HTML → inline is fine.** Web status pages (403 from
  `perm_gate`, `serve_error`'s 404/500) and small ~10–15 line fragments
  whose shape never changes stay as `sb_append_cstr` calls next to the code
  that serves them.

Companion layout rule: pages don't clamp their width — content renders at
`width: auto` inside the shell's padded `<main>` (the standalone auth pages
pad the viewport instead), so `max-w-*` belongs only to the storefront shell.

## Rules

1. **Never edit `build/h_to_html/`.** It is a build output; change
   `display/*.tt` instead. It is regenerated on every build.
2. **Every island must parse as C in the including function.** An island that
   references a variable the function does not have is a compile error, which
   is the point — but it means you cannot read a template without knowing its
   host function.
3. **Use `ESCAPED` for anything untrusted**, `STR` for data you own.
4. **Do not `#include` a `.c` file.** The build globs every `.c` under `src/`,
   so `#include "src/layout/header.c"` compiles that file twice and fails at
   link time with *multiple definition of `render_page_header`*. Include the
   `.h`. (This exact regression is in [decisions.md](decisions.md) D6.)

## Resolved wart: signed-char hex escapes

`compile_byte_array` used to print `s.data[i]` — a **signed** `char` — with
`%02x`, emitting `\xffffffe2` for UTF-8 bytes. It now casts to
`(unsigned char)`, so every byte is a two-digit `\xNN` escape and isolated
translation units including a generated header compile warning-free. The
old workaround note in [dev-log.md](dev-log.md) is historical.
