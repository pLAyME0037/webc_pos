*update this*
Finish task 3 in the master-child UI. Tasks 1 and 2 are already done — do not rewrite them unless task 3 requires a minimal hook. Do not implement task 4 yet.

## Already done (context only — preserve behavior)
1. **Fuzzy matching for `COL_TYPE_INPUT_SELECT` in composite and chain columns**
   - Works inside `MD_STACK` / composite (`subcols`) and `MD_FK_CHAIN` columns, not only flat columns.
   - Case-insensitive, partial, out-of-order token match across all sub-column / chain level labels.
   - Preserves `?q_<col>` query param, SQL binding with `ESCAPE '!'`, and non-JS `<datalist>` fallback.
   - Client-side suggestion cache per column/route (reuse this cache in task 3).
2. **Instant scroll restoration for `#sidebar` and `master_child`**
   - Saves `#sidebar` `scrollTop` and master-child list container `scrollTop`/`scrollLeft` to `sessionStorage` on route change, unload, and `#mc-root` swap.
   - Synchronous restore (`el.scrollTop = saved`) with no `behavior: 'smooth'`, CSS transitions, or `setTimeout`.
   - `js/sidebarSwitcher.js` (`scrollToActive`) prefers cached scroll position over smooth-scrolling.

## Task to implement (3): Master Create overlay window beside Trash tab

### Trigger & window behavior
- In `display/component/master_child.h.tt`, replace the always-expanded inline master Create form with a toggle button placed directly beside `Trash (<span data-trash-total>...</span>)`.
- Clicking the button opens a floating/modal overlay window above the current workspace (`width: 65vw; height: auto; max-height: 90vh; overflow: auto;` on desktop; full width on narrow viewports).
- Minimizing (via header button or `Escape`) hides the overlay back to the trigger button **without clearing entered form values or selected files**. Re-opening restores draft state.
- Decide/document behavior on `#mc-root` swap: reset draft when navigating to a different master scope; preserve within same scope.
- Keep `role="dialog"`, `aria-modal="true"`, and focus return to the trigger button on minimize.
- Keep keyboard navigation predictable: standard `Tab` / `Shift+Tab` inside the dialog; `ArrowUp`/`ArrowDown` + `Enter` inside the right-hand selectable option lists; `Escape` minimizes.

### Two-column split layout
- **Left pane (`Add Required Data`):**
  - Render all non-computed master fields (mark required vs optional clearly). Confirm: rename label if optional fields are included, or filter visually.
  - Support text, number, date, time, select dropdowns, radio groups, and checkboxes.
- **Right pane (`Auto Complete` / active-field panel):**
  - Updates dynamically whenever a left-pane field receives focus/click:
    - `COL_TYPE_TEXTAREA` → large multi-line textarea synced bidirectionally with the left-pane field.
    - `COL_TYPE_FK_SELECT` → full clickable option list synced with the field (highlight current selection).
    - `COL_TYPE_INPUT_SELECT` → cached recommendation / fuzzy-match suggestion list from task 1 (click to fill).
    - `COL_TYPE_IMG` → live image preview fitted cleanly (`object-fit: contain`) without overflowing the panel.
    - `COL_TYPE_DATE` *(new)* → manual typing + day/month/year pickers + "Current Date" button (local date). Canonical submitted value: `YYYY-MM-DD`.
    - `COL_TYPE_TIME` *(new)* → manual typing + 12-hour (`1–12`), minute (`00–59`), `AM`/`PM` selectors + "Current Time" button (local time). Canonical submitted value: `[FILL IN: 24h HH:MM or 12h HH:MM AM/PM]`.
  - Show a neutral empty state when no mapped field is active.
  - Confirm whether `COL_TYPE_DATE` / `COL_TYPE_TIME` already exist in backend enums/schema; if adding them, add enum handling, server validation, and non-JS input fallback (`<input type="date">` / `<input type="time">`).
  - Remove buildin <select> <date> default dropdown and default web date time as in for this component build it own picker and ui.

### Form & integration contract (do not break)
- Keep on the `<form>`: `method="POST"`, `enctype="multipart/form-data"`, `data-md-kind="master"`, `data-md-scope`, `data-md-op="create"`, and all existing field `name` attributes.
- Ensure JS modules keep working with the form inside the overlay: `js/ListExpandSwitcher.js`, `js/GeoCascade.js`, `js/ImageUpload.js`.
- Keep existing scroll restoration and `#mc-root` swap behavior working.

### Verification
- Run `test/pos_test.py` and `test/crud_contract_test.py` and report results.
- Verify no console errors when opening, editing, minimizing, reopening, submitting, and switching routes.
- Update relevant tests and docs if `COL_TYPE_DATE` / `COL_TYPE_TIME` are added.

## Deferred queue (do NOT implement now)
4. **Nvim Telescope-style fuzzy finder overlay**
   - `Ctrl+Shift+F`: overlay with search input, matching results, and right-side preview pane searching routes, `config.title`, etc., gated strictly by auth and permissions.
   - `Ctrl+Shift+P`: show up to 25 previously visited routes. *(Note: conflicts with browser Print dialog / DevTools Command Palette — confirm shortcut or `preventDefault()` later.)*

## Rules
- Inspect existing files before editing; do not guess selector names, column enum values, or wire formats.
- Ask before changing backend schemas or adding new column types if their server-side definitions do not exist yet.
