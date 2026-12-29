#ifndef MASTER_CHILD_H_
#define MASTER_CHILD_H_

#include <stddef.h>

#include "paging.h"
#include "../http/serve.h"
#include "../../src/db/sql.h"

// =========================================================================
// Master-child view interface.
//
// Stable API: modules compose their own MD_MasterConfig (column shapes come
// from the entity files) and hand it to serve_master_child(). Adding another
// master-child page never requires editing this header or its engine.
// =========================================================================

typedef struct {
    const char *id;     /* TEXT pk (legacy numeric string or uuid) */
    const char *label;  /* aliased from id or temp_strdup - never mutated */
} MD_Option;

typedef enum {
    COL_TYPE_TEXT,
    COL_TYPE_NUM,
    COL_TYPE_DATE,
    COL_TYPE_TIME,
    COL_TYPE_TEXTAREA,
    COL_TYPE_FK_SELECT,
    COL_TYPE_INPUT_SELECT,
    COL_TYPE_IMG,
    COL_TYPE_COMPOSITE,
    COL_TYPE_PIVOT,
} Col_Type;

/* One bitmask per column: the kind lives in the low 4 bits (9 kinds),
 * the rest are independent booleans. */
#define MD_COL_TYPE_BITS  4
#define MD_COL_TYPE_MASK  ((1u << MD_COL_TYPE_BITS) - 1)
#define MD_COL_NULLABLE   (1u << 4)
#define MD_COL_FK_CASCADE (1u << 5) /* leaf of a parent-scoped cascade */
#define MD_COL_HIDDEN     (1u << 6) /* never a query box */
#define MD_COL_COMPUTED   (1u << 7) /* display-only; no form input */
#define MD_COL_FORM_ONLY  (1u << 8) /* form input only; no table cell/box */
#define MD_COL_RADIO      (1u << 9) /* fixed choices[] render as radio group */
#define MD_COL_CHECKBOX   (1u << 10) /* binary choices[] render as checkbox */

typedef struct {
	const char *header_bg;   /* e.g. "cat:bg-gray-200" */
	const char *header_text; /* e.g. "cat:text-gray-700" */
	const char *header_size; /* e.g. "text-sm" (child default: "text-xs") */
	const char *cell_bg;     /* e.g. "" */
	const char *cell_text;   /* e.g. "cat:text-gray-700" */
	const char *cell_size;   /* e.g. "text-sm" */
} MD_Table_Style;

typedef struct {
	const char *table;         /* e.g. "translations" */
	const char *group_col;     /* e.g. "trans_key" */
	const char *dim_fk_col;    /* e.g. "language_id" */
	const char *val_col;       /* e.g. "trans_value" */
	const char *dim_table;     /* e.g. "languages" */
	const char *dim_code_col;  /* e.g. "code" */
	const char *dim_label_col; /* e.g. "name" */
	const char *dim_where;     /* e.g. "is_active = 1" (optional) */
	const char *field_prefix;  /* e.g. "val_" -> input name val_<code> */
	int soft_delete;           /* 1 = filter deleted_at IS NULL/NOT NULL */
} MD_Pivot_Def;

typedef struct {
	char id[40];
	char code[32];
	char label[96];
} MD_Pivot_Dim;

typedef struct {
	size_t col_idx;            /* Column index in owning config/child cols. */
	const MD_Pivot_Dim *dims;  /* Shared request-scoped array (not freed per row). */
	size_t dim_count;
	char **vals;               /* length = dim_count (temp_strdup or ""). */
} MD_Row_Pivot;
/* One hop up an FK parent chain (village > commune > district > province).
 * The engine joins generically from the metadata, so no entity names live
 * in the engine. `fk_column` sits on the previous level (the leaf column's
 * own table for the first hop), `table`/`label_column` describe the parent. */
typedef struct {
    const char *label;
    const char *fk_column;
    const char *table;
    const char *label_column;
} MD_ChainStep;

typedef struct MD_Column {
    MD_Option  *opt;        /* runtime: FK dropdown options */
    const char *name;
    const char *label;
    const char *fk_table;
    const char *fk_label;
    const char *fk_where;   /* raw WHERE fragment scoping the option query */
    int fk_no_soft_delete;  /* FK target has no deleted_at column (e.g.
                             * chart_of_accounts): the options query must
                             * not append the live/soft-delete gate. */
    const char *fk_value;
    unsigned    flags;      /* Md_Col_Flags: kind + booleans */
    size_t      opt_count;

    /* Parent chain for an FK_CASCADE column (empty for flat FKs). */
    const MD_ChainStep *chain;
    size_t              chain_count;

    /* Sub-columns for composite cells */
    struct MD_Column *subcols;      /* Array of child sub-columns */
    const char       *style;        /* "stack", "avatar", "activity" */
    const char       *read_sql;     /* Custom read/CASE SQL expression */
    const char      **choices;      /* NULL-terminated choice string list */
    size_t            subcol_count; /* Number of sub-columns */
    const MD_Pivot_Def *pivot;
} MD_Column;

static inline Col_Type md_col_type(const MD_Column *c) {
    return (Col_Type) (c->flags & MD_COL_TYPE_MASK);
}
static inline int md_col_nullable(const MD_Column *c) {
    return (c->flags & MD_COL_NULLABLE) != 0;
}
static inline int md_col_fk_cascade(const MD_Column *c) {
    return (c->flags & MD_COL_FK_CASCADE) != 0;
}
static inline int md_col_hidden(const MD_Column *c) {
    return (c->flags & MD_COL_HIDDEN) != 0;
}
static inline int md_col_computed(const MD_Column *c) {
    return (c->flags & MD_COL_COMPUTED) != 0;
}
static inline int md_col_form_only(const MD_Column *c) {
    return (c->flags & MD_COL_FORM_ONLY) != 0;
}
static inline int md_col_radio(const MD_Column *c) {
    return (c->flags & MD_COL_RADIO) != 0;
}
static inline int md_col_checkbox(const MD_Column *c) {
    return (c->flags & MD_COL_CHECKBOX) != 0;
}
static inline int md_col_composite(const MD_Column *c) {
    return c->subcols != NULL && c->subcol_count > 0;
}

/* A grouped widget gate. Every md_*.h.tt form ladder asks the same repeated
 * questions about a column (image? FK lookup? fixed choice list? textarea?),
 * so md_widget_kind() answers them ONCE, in the canonical order the templates
 * already use. A site dispatches with `switch (md_widget_kind(fw))` and lists
 * only the cases it actually renders; a kind the site does not list falls to
 * `default` (the generic input) -- exactly what the old else-if ladder did
 * when a column matched no earlier branch. */
typedef enum {
    MDW_IMG,
    MDW_FK,       /* COL_TYPE_FK_SELECT, or INPUT_SELECT bound to a table */
    MDW_CHOICES,  /* fixed choices[] string list */
    MDW_TEXTAREA,
    MDW_INPUT,    /* generic text/number/date/time <input> (the fallthrough) */
    MDW_PIVOT,
} MD_Widget;

static inline MD_Widget md_widget_kind(const MD_Column *c) {
    Col_Type t = md_col_type(c);
    if (t == COL_TYPE_IMG) return MDW_IMG;
    if (t == COL_TYPE_PIVOT) return MDW_PIVOT;
    if (t == COL_TYPE_FK_SELECT ||
        (t == COL_TYPE_INPUT_SELECT && c->fk_table != NULL)) return MDW_FK;
    if (c->choices != NULL) return MDW_CHOICES;
    if (t == COL_TYPE_TEXTAREA) return MDW_TEXTAREA;
    return MDW_INPUT;
}

/* The master <td> display ladder: composite cell, cascaded FK (implode
 * lines), plain FK (label + raw code), long text (clamped + tooltip), or
 * bare text. The order mirrors the old if/else-if chain in
 * master_child.h.tt -- a cascade column wins over its plain-FK binding,
 * exactly as before. */
typedef enum {
    MDC_COMPOSITE,
    MDC_PIVOT,
    MDC_CASCADE,
    MDC_FK,
    MDC_TEXTAREA,
    MDC_PLAIN,
} MD_Cell;

static inline MD_Cell md_cell_kind(const MD_Column *c) {
    if (md_col_composite(c)) return MDC_COMPOSITE;
    if (md_col_type(c) == COL_TYPE_PIVOT) return MDC_PIVOT;
    if (md_col_fk_cascade(c)) return MDC_CASCADE;
    if (c->fk_table != NULL &&
        (md_col_type(c) == COL_TYPE_FK_SELECT ||
         md_col_type(c) == COL_TYPE_INPUT_SELECT)) return MDC_FK;
    if (md_col_type(c) == COL_TYPE_TEXTAREA) return MDC_TEXTAREA;
    return MDC_PLAIN;
}

/* TEXTAREA cells carry payloads (alerts.raw_payload, notes.body,
 * shifts.notes): a bare dump scrolls the whole table row open. The cell
 * renderer clamps to two lines and hides the rest behind a title tooltip,
 * and a JSON payload collapses to ONE line with an entry-count badge so
 * the row height stays uniform. md_json_top_entries walks the value with
 * depth/string/escape tracking and counts only the commas at depth 1, so
 * nested objects contribute their keys - not their inner commas - to the
 * total; whitespace-only containers ({}, []) report 0. */
static inline int md_cell_is_json(const char *s) {
    if (s == NULL) return 0;
    while (*s == ' ' || *s == '\n' || *s == '\t' || *s == '\r') ++s;
    return *s == '{' || *s == '[';
}

static inline int md_json_top_entries(const char *s) {
    int depth = 0, in_str = 0, esc = 0, commas = 0, content = 0;
    if (s == NULL) return 0;
    for (; *s; ++s) {
        char c = *s;
        if (esc) { esc = 0; continue; }
        if (in_str) {
            if (c == '\\') { esc = 1; continue; }
            if (c == '"') { in_str = 0; continue; }
            if (depth == 1) content = 1;
            continue;
        }
        if (c == '"') { in_str = 1; if (depth == 1) content = 1; continue; }
        if (c == '{' || c == '[') {
            if (depth == 1) content = 1;
            ++depth;
            continue;
        }
        if (c == '}' || c == ']') { if (depth > 0) --depth; continue; }
        if (depth == 1) {
            if (c == ',') { ++commas; continue; }
            if (c != ' ' && c != '\n' && c != '\t' && c != '\r' &&
                c != ':') content = 1;
        }
    }
    return (content || commas) ? commas + 1 : 0;
}

static inline const MD_Row_Pivot *md_row_pivot_find(const MD_Row_Pivot *pivots,
													size_t count,
													size_t col_idx) {
	for (size_t i = 0; i < count; ++i) {
		if (pivots[i].col_idx == col_idx) {
			return &pivots[i];
		}
	}
	return NULL;
}
/* The child query-row box ladder: a real <select> for static FK lookups, a
 * search <input> + <datalist> for named INPUT_SELECT columns, and a bare
 * search <input> for everything else queryable. Cascade columns are routed
 * to the bare input -- the old template skipped both boxed forms for them. */
typedef enum {
    MDQ_SELECT,
    MDQ_DATALIST,
    MDQ_TEXT,
} MD_QueryBox;

static inline MD_QueryBox md_query_box_kind(const MD_Column *c) {
    Col_Type t = md_col_type(c);
    if (t == COL_TYPE_FK_SELECT && !md_col_fk_cascade(c)) return MDQ_SELECT;
    if (t == COL_TYPE_INPUT_SELECT && c->name != NULL) return MDQ_DATALIST;
    return MDQ_TEXT;
}

#define MD_TAB_COLS(...)                                                      \
    .columns      = (MD_Column[]) { __VA_ARGS__ },                            \
    .column_count = sizeof((MD_Column[]) { __VA_ARGS__ }) / sizeof(MD_Column)

/* MD_FIELD's 3rd arg is the whole flag word: kind | boolean bits. */
#define MD_FIELD(name_, label_, flags_, ...) \
    ((MD_Column) {                           \
        .name  = (name_),                    \
        .label = (label_),                   \
        .flags = (unsigned) (flags_), __VA_ARGS__ })

/* 4th arg is the display column (fk_label) used by the option query
 * `SELECT id, <4th> FROM <table>` and the row fallback lookup. Scope the
 * options with a raw WHERE fragment via `.fk_where = ...` in __VA_ARGS__
 * (later designated initializer wins), e.g. dict-backed selects:
 *   MD_FK("status_id", "Status", "dictionaries", "label",
 *         COL_TYPE_FK_SELECT,
 *         .fk_where = "category = 'ORDER_STATUS'", .flags = ... ) */
#define MD_FK(name_, label_, table_, label_col_, flags_, ...)\
    ((MD_Column) {                                   \
       .name     = (name_),                          \
       .label    = (label_),                         \
       .fk_table = (table_),                         \
       .fk_label = (label_col_),                     \
       .flags    = (unsigned) (flags_), __VA_ARGS__ })

#define MD_CHOICE(name_, label_, choices_, flags_, ...)\
    ((MD_Column) {                             \
        .name    = (name_),                    \
        .label   = (label_),                   \
        .flags   = (unsigned) (flags_),        \
        .choices = (choices_), __VA_ARGS__ })

/* FK leaf with an ancestor chain. The extra args are MD_CHAIN(...) steps,
 * nearest parent first:
 *   MD_FK_CHAIN("village_id", "Village", "villages", "name_kh",
 *       COL_TYPE_FK_SELECT | MD_COL_NULLABLE | MD_COL_FK_CASCADE,
 *       MD_CHAIN("Commune", "commune_id", "communes", "name_kh"),
 *       MD_CHAIN("District", "district_id", "districts", "name_kh"),
 *       MD_CHAIN("Province", "province_id", "provinces", "name_kh"))
 * The engine renders the leaf cell as label/value lines (Village, Commune,
 * ...) and derives the LEFT JOINs from this metadata. */
#define MD_CHAIN(label_, fk_column_, table_, label_col_) \
    ((MD_ChainStep) {                                   \
        .label        = (label_),                       \
        .fk_column    = (fk_column_),                   \
        .table        = (table_),                       \
        .label_column = (label_col_) })

#define MD_FK_CHAIN(name_, label_, table_, label_col_, flags_, ...) \
    ((MD_Column) {                                                  \
        .name        = (name_),                                     \
        .label       = (label_),                                    \
        .fk_table    = (table_),                                    \
        .fk_label    = (label_col_),                                \
        .flags       = (unsigned) (flags_),                         \
        .chain       = (MD_ChainStep[]) { __VA_ARGS__ },            \
        .chain_count = sizeof((MD_ChainStep[]) { __VA_ARGS__ })     \
                       / sizeof(MD_ChainStep) })

/* A search box with suggestions: the query row renders an <input> whose
 * <datalist> is fed from .choices, else the fk labels ( fk_table +
 * fk_label, soft-delete/fk_where scoped, capped at 200), else the
 * distinct values of this column in its own table. Forms: fk-backed
 * keeps the FK <select> storing the id; a plain column renders
 * <input list> storing the text. No JS - the browser filters the
 * server-rendered <datalist> as you type. */
#define MD_INPUT_SELECT(name_, label_, flags_, ...) \
    ((MD_Column) {                          \
        .name  = (name_),                   \
        .label = (label_),                  \
        .flags = (unsigned) (flags_), __VA_ARGS__ })

#define MD_STACK(label_, ...) {                   \
    .label        = (label_),                     \
    .flags        = COL_TYPE_COMPOSITE,           \
    .style        = "stack",                      \
    .subcols      = (MD_Column[]) { __VA_ARGS__ },\
    .subcol_count = sizeof((MD_Column[]) { __VA_ARGS__ })/sizeof(MD_Column) }

#define MD_AVATAR(label_, ...) {                  \
    .label        = (label_),                     \
    .flags        = COL_TYPE_COMPOSITE,           \
    .style        = "avatar",                     \
    .subcols      = (MD_Column[]) { __VA_ARGS__ },\
    .subcol_count = sizeof((MD_Column[]) { __VA_ARGS__ })/sizeof(MD_Column) }

#define MD_ACTIVITY(label_, ...) {                \
    .label        = (label_),                     \
    .flags        = COL_TYPE_COMPOSITE | MD_COL_COMPUTED, \
    .style        = "activity",                   \
    .subcols      = (MD_Column[]) { __VA_ARGS__ },\
    .subcol_count = sizeof((MD_Column[]){ __VA_ARGS__ })/sizeof(MD_Column) }

/* Severity-style pill for one text value (CRITICAL red, WARN amber,
 * INFO blue, anything else grey). */
#define MD_BADGE(label_, ...) {                   \
    .label        = (label_),                     \
    .flags        = COL_TYPE_COMPOSITE | MD_COL_COMPUTED, \
    .style        = "badge",                      \
    .subcols      = (MD_Column[]) { __VA_ARGS__ },\
    .subcol_count = sizeof((MD_Column[]){ __VA_ARGS__ })/sizeof(MD_Column) }

/* Before/after JSON diff: old value on a red line, new on a green one. */
#define MD_DIFF(label_, ...) {                    \
    .label        = (label_),                     \
    .flags        = COL_TYPE_COMPOSITE | MD_COL_COMPUTED, \
    .style        = "diff",                       \
    .subcols      = (MD_Column[]) { __VA_ARGS__ },\
    .subcol_count = sizeof((MD_Column[]){ __VA_ARGS__ })/sizeof(MD_Column) }

#define MD_PIVOT_TABLE(name_, label_, pivot_def_, ...) \
	((MD_Column) { \
		.name = (name_), \
		.label = (label_), \
		.flags = COL_TYPE_PIVOT | MD_COL_COMPUTED, \
		.style = "table", \
		.pivot = (pivot_def_), __VA_ARGS__ })

#define MD_PIVOT_STACK(name_, label_, pivot_def_, ...) \
	((MD_Column) { \
		.name = (name_), \
		.label = (label_), \
		.flags = COL_TYPE_PIVOT | MD_COL_COMPUTED, \
		.style = "stack", \
		.pivot = (pivot_def_), __VA_ARGS__ })

/* values[0] is the row id; column ci starts at its first slot below. Flat
 * columns keep the historic values[ci + 1] identity; a composite column
 * spans subcol_count slots. */
static inline size_t md_col_slot(const MD_Column *cols, size_t ci) {
    size_t slot = 1;
    for (size_t i = 0; i < ci; ++i) {
        if (cols[i].subcols != NULL && cols[i].subcol_count > 0) {
            slot += cols[i].subcol_count;
        } else {
            slot += 1;
        }
    }
    return slot;
}

/* Is this FK id among the column's offered (LIVE-only) options? */
static inline int md_opt_has_id(const MD_Column *col, const char *id) {
    if (col == NULL || id == NULL || id[0] == '\0') {
        return 0;
    }
    for (size_t i = 0; i < col->opt_count; ++i) {
        if (strcmp(id, col->opt[i].id) == 0) {
            return 1;
        }
    }
    return 0;
}


typedef struct {
    char  **values;
    char  **disp;
    size_t  value_count;
    MD_Row_Pivot *pivots;
    size_t pivot_count;
} MD_ChildRow;

typedef struct {
    Page_Info    page_info;
    MD_ChildRow *items;
    size_t       count;
    size_t       capacity;
} MD_ChildRows;

typedef struct MD_Column MD_Column;

typedef struct {
    MD_Column *items;
    size_t     count;
} MD_Columns;

#define MD_COLS_INIT(...) {                                                   \
    .items = (MD_Column[]) { __VA_ARGS__ },                                   \
    .count = sizeof((MD_Column[]) { __VA_ARGS__ }) / sizeof(MD_Column),       \
}
#define MD_COLS(...) ((MD_Columns) MD_COLS_INIT(__VA_ARGS__))

typedef struct {
    MD_Columns   cols;
    const char  *table;
    const char  *title;
    const char  *fk_column;
    const char  *fk_subquery;
    const char  *id_column;
    const char  *crud_path;
    /* Paging name (query keys + tbody container) when it must differ from
     * the table: notes_demo keeps the public notes_page / mc-tbody-notes-*
     * names. NULL = use table. */
    const char  *page_name;
    const char **sum_columns;
    size_t       sum_column_count;
    int          soft_delete;
    int          no_delete;
    MD_Table_Style style;
} MD_ChildTab;

/* Paging name for a child window: page_name when declared (notes_demo
 * pages as notes), else the table name. */
const char *md_child_page_prefix(const MD_ChildTab *ct);

/* Phase 5: soft-delete/restore cascades - the old trg_soft_del_* /
 * trg_restore_* trigger bodies (0003/0007/0012/0014), keyed by the audit
 * table name. Unknown tables are a no-op. The SERVE_SOFT_DELETE macro
 * calls both inside its transaction (webc_template.h declares the pair
 * too, for translation units that do not include this header). */
bool md_soft_delete_cascade(db_t *db, const char *table, String_View id);
bool md_restore_cascade(db_t *db, const char *table, String_View id);

typedef struct {
    MD_Columns    cols;
    MD_ChildTab  *children;
    const char   *table;
    const char   *title;
    const char   *id_column;
    const char   *crud_path;   /* POST base: /create, /{id}/update|delete */
    const char  **sum_columns;
    size_t        sum_column_count;

    size_t        children_count;
    int           soft_delete;
    int           read_only;
    int           no_live;
    int           no_create;
    int           create_only;
    int           no_delete;   /* no /delete route (financial history) */
    const char   *toolbar_html;

    /* Deep-link flag filters (wiki/finance.md 4.4: every dashboard queue
     * row links to a PRE-filtered page). Two parallel NULL-terminated
     * arrays: flag_params[i] is a query-string parameter name, flag_where[i]
     * the WHERE fragment ANDed in when that parameter is present. The
     * fragment may contain the literal token {v}, replaced by the
     * parameter's value after a strict [A-Za-z0-9_-]{1,32} check (so
     * ?status=SUBMITTED -> status = 'SUBMITTED' while a hostile value
     * never reaches SQL); a fragment without {v} is presence-only
     * (?below_min=1). Both arrays must be terminated with NULL. */
    const char *const *flag_params;
    const char *const *flag_where;
	const char *group_by;   /* e.g. "trans_key" -> SELECT DISTINCT */
	const char *order_by;   /* default: "created_at DESC" */
	const char *id_param;   /* non-NULL -> POST body hidden field instead of URL id */
	MD_Table_Style style;
} MD_MasterConfig;

/* Columns rendered as table cells / query boxes: everything except the
 * form-only inputs (e.g. a geo code + parent FK that the table hides). */
static inline size_t md_display_count(const MD_MasterConfig *config) {
    size_t count = 0;
    for (size_t i = 0; i < config->cols.count; ++i) {
        if (!md_col_form_only(&config->cols.items[i])) ++count;
    }
    return count;
}

typedef struct {
    MD_Column *col;
    MD_Option *items;
    size_t     count;
    size_t     capacity;
    MD_Pivot_Dim *pivot_dims;
    size_t pivot_dim_count;
} MD_FormCol;

typedef struct {
    MD_FormCol *items;
    size_t      count;
    size_t      capacity;
} MD_FormCols;

typedef struct {
    const char *label; /* part label, e.g. "Commune" */
    const char *value; /* resolved display value (temp owned) */
    const char *field; /* owning column name, drives child-tab highlight */
} MD_ImplodeLine;

typedef struct {
    const char     *id;
    char          **values;
    char          **disp;
    size_t          value_count;
    MD_ImplodeLine *implode;
    size_t          implode_count;
    size_t          implode_capacity;
    MD_Row_Pivot   *pivots;
    size_t          pivot_count;
    MD_ChildRows   *children;
    size_t          children_count;
} MD_MasterRow;

typedef struct {
    MD_MasterRow *items;
    size_t        count;
    size_t        capacity;
} MD_MasterRows;

const char *md_cascade_json(db_t *db, const MD_MasterRows *rows,
                            const MD_MasterConfig *config);

void serve_master_child(Serve_Context *sc, const MD_MasterConfig *config);

#endif // MASTER_CHILD_H_
