#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include "master_child.h"
#include "src/db/db.h"
#include "src/helper/cells.h"
#include "src/layout/header.h"
#include "src/i18n/i18n.h"
#include "src/layout/footer.h"
#include "src/http/utils.h"
#include "src/layout/paging.h"

// =========================================================================
// Master-child view engine: loads a configured master table plus its child
// tabs and renders the page. Pure interface implementation -- no knowledge
// of any concrete page (see people.c for the /people composition).
// =========================================================================

// ---- data loading -------------------------------------------------------

static MD_MasterRows *md_master_rows_new(void) {
    MD_MasterRows *rows = malloc(sizeof(MD_MasterRows));
    rows->items = NULL;
    rows->count = 0;
    rows->capacity = 0;
    return rows;
}

static void md_master_rows_free(MD_MasterRows *rows) {
    if (!rows) return;
    for (size_t i = 0; i < rows->count; ++i) {
        MD_MasterRow *row = &rows->items[i];
        free(row->values);
        free(row->disp);
        free(row->implode);
        if (row->children) {
            for (size_t ci = 0; ci < row->children_count; ++ci) {
                MD_ChildRows *crows = &row->children[ci];
                for (size_t j = 0; j < crows->count; ++j) {
                    free(crows->items[j].values);
                    free(crows->items[j].disp);
                }
                free(crows->items);
            }
            free(row->children);
        }
    }
    free(rows->items);
    free(rows);
}

static char *col_to_str(sql_stmt *stmt, int col) {
    const char *val = sql_column_text(stmt, col);
    return val ? temp_strdup(val) : temp_strdup("");
}

// Quote a TEXT id for literal use in generated SQL (' -> '' everywhere;
// backslash doubled ONLY on MySQL, where it is a string escape by default
// - without this, an id of \' would survive quote-doubling and terminate
// the literal (URL-path ids reach here, so that is a real injection on
// the mysql dialect). sqlite/pg read backslash as a plain character;
// escaping it there would corrupt the value.
static const char *md_sql_quote(const char *s, sql_lang_t lang) {
    String_Builder sb = {0};
    for (const char *p = s; *p; ++p) {
        if (*p == '\'') sb_append_cstr(&sb, "''");
        else if (*p == '\\' && lang == SQL_MYSQL) sb_append_cstr(&sb, "\\\\");
        else sb_append_buf(&sb, p, 1);
    }
    sb_append_null(&sb);
    char *copy = temp_strdup(sb.items);
    sb_free(sb);
    return copy;
}

static const char *md_col_sql(const MD_Column *col) {
    if (col->read_sql != NULL && col->read_sql[0] != '\0') {
        return col->read_sql;
    }
    return col->name;
}

static char *build_column_list(const MD_ChildTab *child) {
    String_Builder sb = {0};
    sb_append_cstr(&sb, child->id_column);
    for (size_t i = 0; i < child->cols.count; ++i) {
        const MD_Column *col = &child->cols.items[i];
        if (col->subcols != NULL && col->subcol_count > 0) {
            for (size_t p = 0; p < col->subcol_count; ++p) {
                sb_append_cstr(&sb, ", ");
                sb_append_cstr(&sb, md_col_sql(&col->subcols[p]));
            }
        } else {
            sb_append_cstr(&sb, ", ");
            sb_append_cstr(&sb, md_col_sql(col));
        }
    }
    sb_append_null(&sb);
    return sb.items;
}

static const char *md_child_where(db_t              *db,
                                  const MD_ChildTab *child,
                                  const char        *master_id,
                                  bool               show_deleted)
{
    const char *trash = "";
    if (show_deleted) trash = " AND deleted_at IS NOT NULL";
    else trash = " AND deleted_at IS NULL";
    if (!child->soft_delete) trash = "";

    char *where_fk = NULL;
    if (child->fk_subquery != NULL) {
        where_fk = temp_sprintf(child->fk_subquery,
                                md_sql_quote(master_id, db->lang));
    } else {
        where_fk = temp_sprintf("%s = '%s'", child->fk_column,
                                md_sql_quote(master_id, db->lang));
    }
    return temp_sprintf("%s%s", where_fk, trash);
}

static bool count_child_rows(db_t              *db,
                             const MD_ChildTab *child,
                             const char        *master_id,
                             bool               show_deleted,
                             size_t            *out)
{
    const char *where = md_child_where(db, child, master_id, show_deleted);
    char *sql = temp_sprintf("SELECT count(*) FROM %s WHERE %s;",
                             child->table, where);
    sql_stmt stmt = {0};
    if (!sql_prepare(db, sql, &stmt)) return false; 

    bool ok = false;
    if (sql_step(&stmt) == SQL_ROW) {
        long long cnt = sql_column_int64(&stmt, 0);
        if (cnt < 0) cnt = 0;
        *out = (size_t)cnt;
        ok = true;
    } else {
        nob_log(NOB_ERROR, "master_child child count %s", db_errmsg(db));
    }
    sql_finalize(&stmt);
    return ok;
}

static bool load_child_rows(db_t              *db,
                            const MD_ChildTab *child,
                            const char        *master_id,
                            bool               show_deleted,
                            const Page_Info   *slice,
                            MD_ChildRows      *out_rows)
{
    char *cols = build_column_list(child);
    const char *where = md_child_where(db, child, master_id, show_deleted);
    const char *limit_offset = "";
    if (slice != NULL) {
        limit_offset = temp_sprintf(" LIMIT %zu OFFSET %zu",
                                    slice->per_page, slice->offset);
    }
    char *sql = temp_sprintf("SELECT %s FROM %s WHERE %s "
                             "ORDER BY %s DESC%s;",
                             cols, child->table, where,
                             child->id_column, limit_offset);
    free(cols);
    sql_stmt stmt = {0};
    if (!sql_prepare(db, sql, &stmt)) { return false; }
    Sql_Step ret;
    for (ret = sql_step(&stmt); ret == SQL_ROW; ret = sql_step(&stmt)) {
        int col_count = sql_column_count(&stmt);
        MD_ChildRow row = {0};
        row.value_count = (size_t)col_count;
        row.values      = malloc((size_t)col_count * sizeof(char *));
        row.disp        = malloc((size_t)col_count * sizeof(char *));
        for (int i = 0; i < col_count; ++i) {
            row.values[i] = col_to_str(&stmt, i);
            row.disp[i]   = temp_strdup(row.values[i]);
        }
        da_append(out_rows, row);
    }
    if (ret != SQL_DONE) {
        nob_log(NOB_ERROR, "master_child: %s", db_errmsg(db));
        sql_finalize(&stmt);
        return false;
    }
    sql_finalize(&stmt);
    return true;
}

// WHERE clause offering only LIVE parents to a FK dropdown / header filter:
// a soft-deleted staff member is not a valid cashier to pick. The fk_where
// filter (e.g. "user_type_dict_id = 'CUSTOMER'") is ANDed in, never replaced.
// Note md_fk_display deliberately does NOT use this gate - see there.
// fk_no_soft_delete columns (FK targets without a deleted_at column, such
// as chart_of_accounts) get no live gate at all - the query would not even
// parse against their schema.
static const char *md_fk_options_where(const MD_Column *col) {
    if (col->fk_where && col->fk_no_soft_delete) {
        return temp_sprintf(" WHERE (%s)", col->fk_where);
    }
    if (col->fk_where) {
        return temp_sprintf(" WHERE (%s) AND deleted_at IS NULL", col->fk_where);
    }
    if (col->fk_no_soft_delete) {
        return "";
    }
    return " WHERE deleted_at IS NULL";
}

// Does this column store the parent id (the cell shows the label via
// md_fk_display, the form renders the FK <select>)? FK_SELECT always
// did once it names a table; INPUT_SELECT only when it is fk-backed -
// a plain INPUT_SELECT stores its own text.
static bool md_id_backed(const MD_Column *col) {
    return col != NULL && col->fk_table != NULL &&
           (md_col_type(col) == COL_TYPE_FK_SELECT ||
            md_col_type(col) == COL_TYPE_INPUT_SELECT);
}

// Fill col->opt (runtime only: ids/labels live in the temp arena, the
// array on the heap - freed here each load or every page render grows).
// Sources by type: .choices if set, else the parent's id+label pairs
// for fk-backed columns (INPUT_SELECT caps at 200 - it ships as
// <datalist> suggestions), else a plain INPUT_SELECT's own distinct
// values in self_table (soft-delete scoped, capped at 200).
static void md_col_load_options(db_t *db, MD_Column *col,
                                const char *self_table, int soft_delete) {
    if (col == NULL) return;
    if (col->subcols != NULL && col->subcol_count > 0) {
        for (size_t p = 0; p < col->subcol_count; ++p) {
            md_col_load_options(db, &col->subcols[p], self_table, soft_delete);
        }
        return;
    }
    if (md_col_fk_cascade(col)) return;
    bool two_col = true;
    char *sql = NULL;
    if (md_col_type(col) == COL_TYPE_INPUT_SELECT && col->choices != NULL) {
        size_t count = 0;
        while (col->choices[count] != NULL) ++count;
        MD_Option *items = NULL;
        if (count > 0) {
            items = malloc(count * sizeof(MD_Option));
            for (size_t i = 0; i < count; ++i) {
                items[i].id = temp_strdup(col->choices[i]);
                items[i].label = items[i].id;
            }
        }
        free(col->opt);
        col->opt = items;
        col->opt_count = count;
        return;
    }
    if (md_id_backed(col) && col->fk_label != NULL) {
        if (md_col_type(col) == COL_TYPE_INPUT_SELECT) {
            sql = temp_sprintf("SELECT id, %s FROM %s%s ORDER BY %s ASC LIMIT 200;",
                    col->fk_label, col->fk_table, md_fk_options_where(col),
                    col->fk_label);
        } else {
            sql = temp_sprintf("SELECT id, %s FROM %s%s ORDER BY %s ASC;",
                    col->fk_label, col->fk_table, md_fk_options_where(col),
                    col->fk_label);
        }
    } else if (md_col_type(col) == COL_TYPE_INPUT_SELECT &&
               self_table != NULL && col->name != NULL) {
        // The suggestion set IS the column's own data (product names,
        // ...): DISTINCT keeps the <datalist> at one entry per value.
        two_col = false;
        sql = temp_sprintf(
                "SELECT DISTINCT %s, %s FROM %s WHERE %s IS NOT NULL "
                "AND %s != ''%s ORDER BY %s ASC LIMIT 200;",
                md_col_sql(col), md_col_sql(col), self_table,
                md_col_sql(col), md_col_sql(col),
                soft_delete ? " AND deleted_at IS NULL" : "",
                md_col_sql(col));
    } else {
        return;
    }
    sql_stmt stmt = {0};
    if (!sql_prepare(db, sql, &stmt)) {
        return;
    }
    MD_Option *items = NULL;
    size_t count = 0, cap = 0;
    Sql_Step ret;
    for (ret = sql_step(&stmt); ret == SQL_ROW; ret = sql_step(&stmt)) {
        if (count == cap) {
            cap = (cap == 0) ? 8 : cap * 2;
            items = realloc(items, cap * sizeof(MD_Option));
        }
        const char *lid = sql_column_text(&stmt, 0);
        if (lid == NULL) {
            items[count].id = temp_strdup("");
        } else {
            items[count].id = temp_strdup(lid);
        }
        if (two_col) {
            const char *l = sql_column_text(&stmt, 1);
            if (l == NULL) {
                items[count].label = temp_strdup("");
            } else {
                items[count].label = temp_strdup(l);
            }
        } else {
            items[count].label = items[count].id;
        }
        count++;
    }
    sql_finalize(&stmt);
    free(col->opt);
    col->opt = items;
    col->opt_count = count;
}

// Label for one FK cell. Looks in the (live-only) option list first, then
// falls back to its own ungated query: a row that still points at a
// soft-deleted parent - pre-cascade legacy data, or a parent the fk_where
// filter hides - must render its name, not a raw uuid.
static const char *md_fk_display(db_t *db, const MD_Column *col, const char *id) {
    if (!md_id_backed(col) || !id || !id[0]) return id;
    for (size_t i = 0; i < col->opt_count; ++i) {
        if (strcmp(id, col->opt[i].id) == 0) return col->opt[i].label;
    }
    if (!db || !col->fk_label) return id;
    char *sql = temp_sprintf("SELECT %s FROM %s WHERE id = '%s';",
                             col->fk_label, col->fk_table,
                             md_sql_quote(id, db->lang));
    sql_stmt stmt = {0};
    if (!sql_prepare(db, sql, &stmt)) return id;
    const char *result = id;
    if (sql_step(&stmt) == SQL_ROW) {
        const char *l = sql_column_text(&stmt, 0);
        if (l && l[0]) result = temp_strdup(l);
    }
    sql_finalize(&stmt);
    return result;
}

// Imploded cell text comes straight from the DB. Legacy seed rows can hold
// non-UTF-8 bytes (the geo fixture does), so coerce every value to valid
// UTF-8 first: valid multibyte sequences pass, each invalid byte becomes
// '?'. Keeps the whole document decodable.
static const char *md_utf8_clean(const char *s)
{
    if (s == NULL) return "";
    const unsigned char *p = (const unsigned char *) s;
    bool clean = true;
    for (const unsigned char *q = p; *q; ) {
        if (*q < 0x80) { ++q; continue; }
        size_t need = 0;
        if ((*q & 0xE0) == 0xC0) need = 1;
        else if ((*q & 0xF0) == 0xE0) need = 2;
        else if ((*q & 0xF8) == 0xF0) need = 3;
        else { clean = false; break; }
        for (size_t i = 1; i <= need; ++i) {
            if (q[i] == '\0' || (q[i] & 0xC0) != 0x80) { clean = false; break; }
        }
        if (!clean) break;
        q += 1 + need;
    }
    if (clean) return temp_strdup(s);

    String_Builder sb = {0};
    for (const unsigned char *q = p; *q; ) {
        if (*q < 0x80) { sb_append_buf(&sb, q, 1); ++q; continue; }
        size_t need = 0;
        if ((*q & 0xE0) == 0xC0) need = 1;
        else if ((*q & 0xF0) == 0xE0) need = 2;
        else if ((*q & 0xF8) == 0xF0) need = 3;
        bool ok = need > 0;
        for (size_t i = 1; ok && i <= need; ++i) {
            if (q[i] == '\0' || (q[i] & 0xC0) != 0x80) ok = false;
        }
        if (ok) {
            sb_append_buf(&sb, q, 1 + need);
            q += 1 + need;
        } else {
            sb_append_buf(&sb, "?", 1);
            ++q;
        }
    }
    sb_append_null(&sb);
    const char *out = temp_strdup(sb.items);
    sb_free(sb);
    return out;
}

static void md_implode_add(MD_MasterRow *row, const char *label,
                           const char *value, const char *field)
{
    if (label == NULL || label[0] == '\0') return;
    if (row->implode_count == row->implode_capacity) {
        size_t cap = row->implode_capacity ? row->implode_capacity * 2 : 16;
        MD_ImplodeLine *grown = realloc(row->implode,
                                        cap * sizeof(MD_ImplodeLine));
        if (grown == NULL) return;
        row->implode = grown;
        row->implode_capacity = cap;
    }
    MD_ImplodeLine *line = &row->implode[row->implode_count++];
    line->label = label;
    line->value = md_utf8_clean(value);
    line->field = field;
}

// FK_CASCADE leaf: resolve the leaf label plus every configured ancestor in
// one query. Joins come from MD_ChainStep metadata, so the engine carries no
// entity names; the leaf's own table/label already live on the column. The
// parts land in the row's implode list and the compact cell renders them as
// a label/value stack (Village > Commune > District > Province).
static void md_implode_chain(db_t *db, MD_MasterRow *row,
                             const MD_Column *col, const char *id)
{
    if (col->fk_table == NULL || col->fk_label == NULL ||
        col->chain == NULL || col->chain_count == 0 ||
        id == NULL || id[0] == '\0') return;

    String_Builder sql = {0};
    sb_appendf(&sql, "SELECT t0.%s", col->fk_label);
    for (size_t i = 0; i < col->chain_count; ++i) {
        sb_appendf(&sql, ", t%zu.%s", i + 1, col->chain[i].label_column);
    }
    sb_appendf(&sql, " FROM %s t0", col->fk_table);
    for (size_t i = 0; i < col->chain_count; ++i) {
        sb_appendf(&sql,
                   " LEFT JOIN %s t%zu ON t%zu.id = t%zu.%s",
                   col->chain[i].table, i + 1, i + 1, i,
                   col->chain[i].fk_column);
    }
    sb_appendf(&sql, " WHERE t0.id = '%s';", md_sql_quote(id, db->lang));
    sb_append_null(&sql);

    sql_stmt stmt = {0};
    if (sql_prepare(db, sql.items, &stmt)) {
        if (sql_step(&stmt) == SQL_ROW) {
            md_implode_add(row, col->label, sql_column_text(&stmt, 0),
                           col->name);
            for (size_t i = 0; i < col->chain_count; ++i) {
                md_implode_add(row, col->chain[i].label,
                               sql_column_text(&stmt, (int) i + 1),
                               col->name);
            }
        } else {
            md_implode_add(row, col->label, id, col->name);
        }
    }
    sql_finalize(&stmt);
    sb_free(sql);
}

static void md_form_cols_free(MD_FormCols *form_col) {
    if (form_col->items != NULL) {
        for (size_t i = 0; i < form_col->count; ++i) {
            if (form_col->items[i].items != NULL) {
                free(form_col->items[i].items);
            }
        }
        free(form_col->items);
        form_col->items    = NULL;
        form_col->count    = 0;
        form_col->capacity = 0;
    }
}

static bool md_form_cols_load(db_t *db, const MD_MasterConfig *config,
                              bool lazy_cascade, MD_FormCols *out) {
    for (size_t i = 0; i < config->cols.count; ++i) {
        MD_FormCol fc = {
            .col = &config->cols.items[i]
        };
        if (fc.col->subcols != NULL && fc.col->subcol_count > 0) {
            for (size_t p = 0; p < fc.col->subcol_count; ++p) {
                md_col_load_options(db, &fc.col->subcols[p],
                                    config->table, config->soft_delete);
            }
        } else if (md_id_backed(fc.col) && fc.col->fk_label != NULL) {
            bool skip_cascade = false;
            if (md_col_fk_cascade(fc.col) && lazy_cascade) {
                skip_cascade = true;
            }
            if (!skip_cascade) {
                char *sql = temp_sprintf("SELECT id, %s FROM %s%s ORDER BY %s ASC;",
                        fc.col->fk_label, fc.col->fk_table,
                        md_fk_options_where(fc.col), fc.col->fk_label);
                sql_stmt stmt = {0};
                if (!sql_prepare(db, sql, &stmt)) {
                    return false;
                }
                Sql_Step ret;
                for (ret = sql_step(&stmt); ret == SQL_ROW; ret = sql_step(&stmt)) {
                    MD_Option o = {0};
                    const char *oid = sql_column_text(&stmt, 0);
                    if (oid == NULL) {
                        o.id = temp_strdup("");
                    } else {
                        o.id = temp_strdup(oid);
                    }
                    const char *l = sql_column_text(&stmt, 1);
                    if (l == NULL) {
                        o.label = temp_strdup("");
                    } else {
                        o.label = temp_strdup(l);
                    }
                    da_append(&fc, o);
                }
                sql_finalize(&stmt);
            }
        }
        da_append(out, fc);
    }
    return true;
}

// ---- data query (the Data query tab's search) ---------------------------

// A column the search may cover: every displayed column; hidden internals
// (deleted_at ...) never appear in the scope dropdown. A composite cell
// counts as ONE scope matching any of its parts.
static bool md_col_queryable(const MD_Column *col) {
    return col && !md_col_hidden(col) && !md_col_form_only(col);
}

#define MD_MAX_SEARCH_TERMS  8
#define MD_MAX_SEARCH_TOKENS 8
#define MD_MAX_RAW_FILTERS   8

// One filter term: LIKE '%token%' over one queryable column (col), or
// over every displayed column when col == NULL. The box value is split
// on spaces: every token must match (AND across tokens) while any cell
// of the column may match it (OR across cells) - so "first last" finds
// the stack row whichever order the parts are typed in. The per-column
// filter row submits ?q_<col>=<text> -- one term per filled box, ANDed;
// the legacy ?q + ?qcol pair is a single term whose col is NULL when
// the scope is empty or unknown (all-columns fallback).
typedef struct {
    const MD_Column *col;      /* scoped column; NULL = all columns */
    String_View      tokens[MD_MAX_SEARCH_TOKENS]; /* "%text%" each */
    size_t           ntokens;  /* >= 1 while the term exists */
    int              nbinds;   /* out: LIKE placeholders this term owns */
} MD_SearchTerm;

typedef struct {
    MD_SearchTerm terms[MD_MAX_SEARCH_TERMS];
    size_t        term_count;
    /* Literal ANDed WHERE fragments with no bind slots: the config's
     * flag filters (?below_min=1, ?status=SUBMITTED, ...) resolved by
     * serve_master_child before the count/load queries run. */
    const char   *raw[MD_MAX_RAW_FILTERS];
    size_t        raw_count;
} MD_Search;

// Append one ANDed term; the value is capped at 100 chars and split on
// spaces into at most MD_MAX_SEARCH_TOKENS "%text%" patterns (empty
// pieces collapse, an all-space value adds no term), so term_count > 0
// is the "searching" test.
static void md_search_add(MD_Search *search, const MD_Column *col,
                          String_View pattern) {
    if (!pattern.count || search->term_count >= MD_MAX_SEARCH_TERMS) return;
    if (pattern.count > 100) pattern.count = 100;
    MD_SearchTerm t = { .col = col };
    String_View rest = pattern;
    while (rest.count > 0 && t.ntokens < MD_MAX_SEARCH_TOKENS) {
        String_View tok = sv_chop_by_delim(&rest, ' ');
        if (tok.count == 0) continue;
        String_Builder pat = {0};
        sb_append_cstr(&pat, "%");
        sb_append_buf(&pat, tok.data, tok.count);
        sb_append_cstr(&pat, "%");
        sb_append_null(&pat);
        t.tokens[t.ntokens++] = sv_from_cstr(temp_strdup(pat.items));
        sb_free(pat);
    }
    if (t.ntokens == 0) return;
    search->terms[search->term_count++] = t;
}

static bool md_search_on(const MD_Search *s) {
    return s && (s->term_count > 0 || s->raw_count > 0);
}

// One literal AND fragment (already validated + {v}-substituted by
// serve_master_child's flag parser). No placeholders, no bind slots.
static void md_search_add_raw(MD_Search *search, const char *frag) {
    if (!search || !frag || !frag[0]) return;
    if (search->raw_count >= MD_MAX_RAW_FILTERS) return;
    search->raw[search->raw_count++] = frag;
}

// Positional placeholders: $1..$N on postgres, ? elsewhere (bind indexes
// stay 1-based in every driver).
static const char *md_ph(db_t *db, int *n) {
    ++*n;
    return db->lang == SQL_POSTGRES ? temp_sprintf("$%d", *n) : "?";
}

// CAST keeps LIKE type-safe on numeric (and any) columns; mysql spells it
// AS CHAR, sqlite/postgres AS TEXT.
static void md_append_like_cast(String_Builder *sb, db_t *db, const char *expr) {
    sb_append_cstr(sb, "CAST(");
    sb_append_cstr(sb, expr);
    sb_append_cstr(sb, db->lang == SQL_MYSQL
                          ? " AS CHAR) LIKE "
                          : " AS TEXT) LIKE ");
}

static void md_append_col_search(String_Builder *cond, db_t *db,
                                 const char *table_name,
                                 const MD_Column *col, int *n)
{
    if (md_id_backed(col) && col->fk_label != NULL) {
        sb_append_cstr(cond, "(");
        md_append_like_cast(cond, db, col->name);
        sb_append_cstr(cond, md_ph(db, n));
        sb_append_cstr(cond, " OR EXISTS (SELECT 1 FROM ");
        sb_append_cstr(cond, col->fk_table);
        sb_append_cstr(cond, " mdq WHERE mdq.deleted_at IS NULL AND mdq.id = ");
        sb_append_cstr(cond, table_name);
        sb_append_cstr(cond, ".");
        sb_append_cstr(cond, col->name);
        sb_append_cstr(cond, " AND ");
        md_append_like_cast(cond, db, temp_sprintf("mdq.%s", col->fk_label));
        sb_append_cstr(cond, md_ph(db, n));
        sb_append_cstr(cond, "))");
    } else {
        md_append_like_cast(cond, db, md_col_sql(col));
        sb_append_cstr(cond, md_ph(db, n));
    }
}

// The whole WHERE for one master view: the soft-delete scope plus the
// table search -- each search term emits one parenthesized cell group
// PER TOKEN (LIKE over the scoped column, or every displayed one, and
// for FK columns over the label the cell shows: a correlated EXISTS,
// so "PAID" finds its orders without a join), the token groups ANDed
// (every word must match some cell of the term's column). Returns ""
// or " WHERE ..."; nbinds counts LIKE placeholders: bind each token's
// pattern to the slots it owns right after sql_prepare
// (md_bind_search).
static const char *md_where(db_t *db, const MD_MasterConfig *config,
                            bool show_deleted, MD_Search *search,
                            int *nbinds)
{
    if (nbinds != NULL) {
        *nbinds = 0;
    }
    String_Builder sb = {0};
    const char *joiner = " WHERE ";
    if (config->soft_delete) {
        if (show_deleted) {
            sb_append_cstr(&sb, " WHERE deleted_at IS NOT NULL");
        } else {
            sb_append_cstr(&sb, " WHERE deleted_at IS NULL");
        }
        joiner = " AND ";
    }

    int total_binds = 0;
    if (md_search_on(search)) {
        for (size_t t = 0; t < search->term_count; ++t) {
            const MD_SearchTerm *term = &search->terms[t];
            String_Builder cond = {0};
            int term_start = total_binds;
            int ph = 0;

            for (size_t ci = 0; ci < config->cols.count; ++ci) {
                const MD_Column *col = &config->cols.items[ci];
                if (!md_col_queryable(col)) continue;
                if (term->col && term->col != col) continue;
                if (cond.count > 0) sb_append_cstr(&cond, " OR ");

                if (col->subcols != NULL && col->subcol_count > 0) {
                    sb_append_cstr(&cond, "(");
                    for (size_t p = 0; p < col->subcol_count; ++p) {
                        if (p > 0) sb_append_cstr(&cond, " OR ");
                        md_append_col_search(&cond, db, config->table, &col->subcols[p], &ph);
                    }
                    sb_append_cstr(&cond, ")");
                } else {
                    md_append_col_search(&cond, db, config->table, col, &ph);
                }
            }

            if (cond.count > 0) {
                // The cell group is identical for every token of this
                // term; emit it once per token, ANDed. One token emits
                // exactly the old single-group bytes.
                for (size_t k = 0; k < term->ntokens; ++k) {
                    sb_append_cstr(&sb, joiner);
                    sb_append_cstr(&sb, "(");
                    sb_append_buf(&sb, cond.items, cond.count);
                    sb_append_cstr(&sb, ")");
                    joiner = " AND ";
                }
                total_binds += ph * (int)term->ntokens;
            }

            search->terms[t].nbinds = total_binds - term_start;
            sb_free(cond);
        }
    }

    // Flag filters: literal fragments, no binds. They AND after the text
    // search so ?status=SUBMITTED?q=... combines cleanly.
    if (search != NULL) {
        for (size_t r = 0; r < search->raw_count; ++r) {
            sb_append_cstr(&sb, joiner);
            sb_append_cstr(&sb, "(");
            sb_append_cstr(&sb, search->raw[r]);
            sb_append_cstr(&sb, ")");
            joiner = " AND ";
        }
    }

    if (nbinds != NULL) {
        *nbinds = total_binds;
    }

    sb_append_null(&sb);
    char *out = temp_strdup(sb.items);
    sb_free(sb);
    return out;
}

// Bind each token's pattern to the LIKE slots it owns (md_where emits
// one group per token with the same placeholder count, so the slots run
// token-outer in order). A NULL search (the trash-badge count ignores
// the filter) has no slots.
static bool md_bind_search(sql_stmt *stmt, const MD_Search *search,
                           int nbinds) {
    if (!search) return true;
    int slot = 1;
    for (size_t t = 0; t < search->term_count && slot <= nbinds; ++t) {
        const MD_SearchTerm *term = &search->terms[t];
        if (term->ntokens == 0 || term->nbinds <= 0) continue;
        int per = term->nbinds / (int)term->ntokens;
        for (size_t k = 0; k < term->ntokens && slot <= nbinds; ++k) {
            for (int b = 0; b < per && slot <= nbinds; ++b, ++slot) {
                if (!sql_bind(stmt, slot, SQL_SV(term->tokens[k])))
                    return false;
            }
        }
    }
    return true;
}

static bool md_load_master_with_children(db_t                  *db,
                                         const MD_MasterConfig *config,
                                         MD_MasterRows         *rows,
                                         const Page_Info       *slice,
                                         const Page_Info       *child_pages,
                                         bool                   show_deleted,
                                         MD_Search             *search)
{
    String_Builder cl = {0};
    sb_append_cstr(&cl, config->id_column);
    for (size_t ci2 = 0; ci2 < config->cols.count; ++ci2) {
        const MD_Column *col = &config->cols.items[ci2];
        if (col->subcols != NULL && col->subcol_count > 0) {
            for (size_t p = 0; p < col->subcol_count; ++p) {
                sb_append_cstr(&cl, ", ");
                sb_append_cstr(&cl, md_col_sql(&col->subcols[p]));
            }
        } else {
            sb_append_cstr(&cl, ", ");
            sb_append_cstr(&cl, md_col_sql(col));
        }
    }
    sb_append_null(&cl);

    int nbinds = 0;
    const char *limit_offset = "";
    if (slice != NULL) {
        limit_offset = temp_sprintf(" LIMIT %zu OFFSET %zu",
                                    slice->per_page, slice->offset);
    }
    char *sql = temp_sprintf("SELECT %s FROM %s%s ORDER BY %s DESC%s;",
                             cl.items, config->table,
                             md_where(db, config, show_deleted, search, &nbinds),
                             "created_at", limit_offset);
    sb_free(cl);
    sql_stmt stmt = {0};
    if (!sql_prepare(db, sql, &stmt)) {
        return false;
    }
    if (!md_bind_search(&stmt, search, nbinds)) {
        sql_finalize(&stmt);
        return false;
    }
    Sql_Step ret;
    for (ret = sql_step(&stmt); ret == SQL_ROW; ret = sql_step(&stmt)) {
        int col_count = sql_column_count(&stmt);
        MD_MasterRow row = {0};
        row.value_count = (size_t)col_count;
        row.values = malloc((size_t)col_count * sizeof(char *));
        row.disp   = malloc((size_t)col_count * sizeof(char *));
        for (int i = 0; i < col_count; ++i) {
            row.values[i] = col_to_str(&stmt, i);
            row.disp[i]   = temp_strdup(row.values[i]);
        }
        row.id = row.values[0];
        if (config->children_count > 0) {
            row.children = malloc(config->children_count * sizeof(MD_ChildRows));
        } else {
            row.children = NULL;
        }
        row.children_count = config->children_count;
        for (size_t ci = 0; ci < config->children_count; ++ci) {
            row.children[ci].items = NULL;
            row.children[ci].count = 0;
            row.children[ci].capacity = 0;
            row.children[ci].page_info = child_pages[ci];

            size_t child_total = 0;
            bool child_ok = count_child_rows(db, &config->children[ci], row.id,
                                             show_deleted, &child_total);
            if (child_ok) {
                page_info_finish(&row.children[ci].page_info, child_total);
                child_ok = load_child_rows(db, &config->children[ci], row.id,
                                           show_deleted,
                                           &row.children[ci].page_info,
                                           &row.children[ci]);
            }
            if (!child_ok) {
                free(row.values);
                free(row.disp);
                for (size_t ci2 = 0; ci2 <= ci; ++ci2) {
                    MD_ChildRows *cr = &row.children[ci2];
                    for (size_t j = 0; j < cr->count; ++j) {
                        free(cr->items[j].values);
                        free(cr->items[j].disp);
                    }
                    free(cr->items);
                }
                free(row.children);
                sql_finalize(&stmt);
                return false;
            }
        }
        da_append(rows, row);
    }
    if (ret != SQL_DONE) {
        nob_log(NOB_ERROR, "master_child: %s", db_errmsg(db));
        sql_finalize(&stmt);
        return false;
    }
    sql_finalize(&stmt);
    return true;
}

// ---- entry point --------------------------------------------------------

// Total master rows (drives the pager; the window itself is applied by
// md_load_master_with_children's LIMIT/OFFSET).
static bool md_count_masters(db_t *db, const MD_MasterConfig *config,
                             bool show_deleted, MD_Search *search,
                             size_t *out) {
    int nbinds = 0;
    const char *where = md_where(db, config, show_deleted, search, &nbinds);
    char *sql = temp_sprintf("SELECT count(*) FROM %s%s;",
            config->table, where);
    sql_stmt stmt = {0};
    if (!sql_prepare(db, sql, &stmt)) return false;
    bool ok = false;
    if (md_bind_search(&stmt, search, nbinds)
        && sql_step(&stmt) == SQL_ROW) {
        *out = (size_t)sql_column_int64(&stmt, 0);
        ok = true;
    } else {
        nob_log(NOB_ERROR, "master_child count: %s", db_errmsg(db));
    }
    sql_finalize(&stmt);
    return ok;
}

// The per-column filter row: the first <tr> inside the master table's
// header row. Lookup columns (COL_TYPE_FK_SELECT) get a <select> of the
// same choices the add form offers (labels are the query values); plain
// columns get a search input; a composite cell queries its main part
// (col->name == parts[0]) and the placeholder names that part. The last
// cell is submit + clear only -- no box. Inputs post into the empty
// #md-query-form anchor (form attribute) as ?q_<col>=<text>, one ANDed
// term per filled box (md_where).
static void md_query_row(String_Builder        *sb,
                         const MD_MasterConfig *config,
                         const MD_FormCols     *form_cols,
                         const char            *md_path,
                         String_View            query,
                         const char            *q_text,
                         const char            *qcol_name,
                         bool                   search_active)
{
#include "build/h_to_html/component/md_child_query_row.h"
}

// Resolve the config's deep-link flag filters (?below_min=1,
// ?status=SUBMITTED - the destinations the dashboard queue hands out)
// into literal AND fragments on the search. The fragment's {v} token
// takes the parameter value, but only after a strict identifier check
// [A-Za-z0-9_-]{1,32}: a hostile value never reaches SQL. A fragment
// without {v} is presence-only.
static void md_apply_flag_filters(const MD_MasterConfig *config,
                                  String_View            query,
                                  MD_Search             *search) {
    if (config->flag_params == NULL || config->flag_where == NULL) return;
    for (size_t fi = 0; config->flag_params[fi] != NULL; ++fi) {
        const char *frag = config->flag_where[fi];
        if (frag == NULL) continue;
        String_View val = sv_from_cstr("");
        if (!form_find(query, config->flag_params[fi], &val)) continue;
        if (strstr(frag, "{v}") == NULL) {
            md_search_add_raw(search, frag);
            continue;
        }
        if (val.count == 0 || val.count > 32) continue;
        bool valid = true;
        for (size_t vi = 0; vi < val.count; ++vi) {
            char ch = val.data[vi];
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
                  || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) {
                valid = false;
                break;
            }
        }
        if (!valid) continue;
        const char *at = strstr(frag, "{v}");
        md_search_add_raw(search,
            temp_sprintf("%.*s%s%s", (int) (at - frag), frag,
                         temp_sprintf("%.*s", (int) val.count, val.data),
                         at + 3));
    }
}

void serve_master_child(Serve_Context *sc, const MD_MasterConfig *config) {
    db_t *db = open_webc_db();
    if (!db) {
        serve_error(sc, 500);
        return;
    }
    bool fragment = page_fragment_requested(sc->query_string);
    bool nojs = form_find(sc->query_string, "nojs", NULL);
    bool lazy_cascade = !nojs;

    String_View del_sv = {0};
    bool show_deleted = config->soft_delete
        && form_find(sc->query_string, "deleted", &del_sv)
        && sv_eq(del_sv, sv_from_cstr("1"));

    String_View q = sv_from_cstr(""), qcol_sv = sv_from_cstr("");
    form_find(sc->query_string, "q", &q);
    form_find(sc->query_string, "qcol", &qcol_sv);
    if (q.count > 100) {
        q.count = 100;
    }
    const char *q_text = "";
    if (q.count > 0) {
        q_text = temp_sprintf("%.*s", (int)q.count, q.data);
    }
    const char *qcol_name = "";
    MD_Search search = {0};
    if (q.count > 0) {
        const MD_Column *legacy_col = NULL;
        for (size_t ci = 0; ci < config->cols.count; ++ci) {
            const MD_Column *col = &config->cols.items[ci];
            if (col->name && md_col_queryable(col)
                    && sv_eq(qcol_sv, sv_from_cstr(col->name))) {
                legacy_col = col;
                qcol_name = col->name;
                break;
            }
        }
        md_search_add(&search, legacy_col, q);
    }
    for (size_t ci = 0; ci < config->cols.count; ++ci) {
        const MD_Column *col = &config->cols.items[ci];
        const char *box_key = NULL;
        if (col->name != NULL) {
            box_key = col->name;
        } else {
            box_key = col->label;
        }
        if (box_key == NULL || !md_col_queryable(col)) {
            continue;
        }
        String_View cv = sv_from_cstr("");
        if (form_find(sc->query_string, temp_sprintf("q_%s", box_key), &cv)) {
            md_search_add(&search, col, cv);
        }
    }

    Page_Info page_info = {0};
    md_apply_flag_filters(config, sc->query_string, &search);
    page_info_parse_session(&page_info, sc, sc->query_string, "page");
    if (!md_count_masters(db, config, show_deleted, &search, &page_info.total)) {
        db_close(db);
        serve_error(sc, 500);
        return;
    }
    page_info_finish(&page_info, page_info.total);

    size_t trash_total = 0;
    if (config->soft_delete) {
        md_count_masters(db, config, true, NULL, &trash_total);
    }

    size_t child_slot_count = 1;
    if (config->children_count > 0) {
        child_slot_count = config->children_count;
    }
    Page_Info child_pages[child_slot_count];
    for (size_t ti = 0; ti < config->children_count; ++ti) {
        const char *c_page_key = temp_sprintf("%s_page", config->children[ti].table);
        const char *c_per_key  = temp_sprintf("%s_per_page", config->children[ti].table);
        page_info_parse(&child_pages[ti], sc->query_string, c_page_key, c_per_key);
    }

    MD_MasterRows *rows = md_master_rows_new();
    MD_FormCols form_cols = {0};
    bool ok = md_load_master_with_children(db, config, rows, &page_info,
                                           child_pages, show_deleted, &search)
              && md_form_cols_load(db, config, lazy_cascade, &form_cols);
    if (ok) {
        for (size_t i = 0; i < config->cols.count; ++i) {
            md_col_load_options(db, &config->cols.items[i],
                                config->table, config->soft_delete);
        }
        for (size_t ti = 0; ti < config->children_count; ++ti) {
            for (size_t cci = 0; cci < config->children[ti].cols.count; ++cci) {
                md_col_load_options(db, &config->children[ti].cols.items[cci],
                                    config->children[ti].table,
                                    config->children[ti].soft_delete);
            }
        }
        for (size_t ri = 0; ri < rows->count; ++ri) {
            MD_MasterRow *r = &rows->items[ri];
            for (size_t ci = 0; ci < config->cols.count; ++ci) {
                const MD_Column *col = &config->cols.items[ci];
                if (col->subcols != NULL && col->subcol_count > 0) {
                    for (size_t p = 0; p < col->subcol_count; ++p) {
                        const MD_Column *scol = &col->subcols[p];
                        size_t slot = md_col_slot(config->cols.items, ci) + p;
                        if (md_col_type(scol) == COL_TYPE_DATE) {
                            r->disp[slot] = (char *)md_date_human(r->values[slot]);
                        } else if (md_id_backed(scol)) {
                            r->disp[slot] = (char *)md_fk_display(db, scol, r->values[slot]);
                        }
                    }
                    continue;
                }
                size_t slot = md_col_slot(config->cols.items, ci);
                if (md_col_type(col) == COL_TYPE_DATE) {
                    r->disp[slot] = (char *)md_date_human(r->values[slot]);
                } else {
                    r->disp[slot] = (char *)md_fk_display(db, col, r->values[slot]);
                }
            }
            for (size_t ti = 0; ti < config->children_count; ++ti) {
                const MD_ChildTab *ct = &config->children[ti];
                MD_ChildRows *cr = &r->children[ti];
                for (size_t cj = 0; cj < cr->count; ++cj) {
                    for (size_t cci = 0; cci < ct->cols.count; ++cci) {
                        const MD_Column *col = &ct->cols.items[cci];
                        if (col->subcols != NULL && col->subcol_count > 0) {
                            for (size_t p = 0; p < col->subcol_count; ++p) {
                                const MD_Column *scol = &col->subcols[p];
                                size_t slot = md_col_slot(ct->cols.items, cci) + p;
                                if (md_col_type(scol) == COL_TYPE_DATE) {
                                    cr->items[cj].disp[slot] = (char *)md_date_human(cr->items[cj].values[slot]);
                                } else if (md_id_backed(scol)) {
                                    cr->items[cj].disp[slot] = (char *)md_fk_display(db, scol, cr->items[cj].values[slot]);
                                }
                            }
                            continue;
                        }
                        size_t slot = md_col_slot(ct->cols.items, cci);
                        if (md_col_type(col) == COL_TYPE_DATE) {
                            cr->items[cj].disp[slot] = (char *)md_date_human(cr->items[cj].values[slot]);
                        } else {
                            cr->items[cj].disp[slot] = (char *)md_fk_display(db, col, cr->items[cj].values[slot]);
                        }
                    }
                }
            }
            for (size_t ci = 0; ci < config->cols.count; ++ci) {
                const MD_Column *col = &config->cols.items[ci];
                if (!md_col_fk_cascade(col)) continue;
                md_implode_chain(db, r, col, r->values[md_col_slot(config->cols.items, ci)]);
            }
        }
    }

    const char *geo_data = NULL;
    if (!nojs) {
        for (size_t i = 0; i < config->cols.count && !geo_data; ++i) {
            if (md_col_fk_cascade(&config->cols.items[i])) {
                geo_data = md_cascade_json(db, rows, config);
            }
        }
    }
    db_close(db);
    if (!ok) {
        md_form_cols_free(&form_cols);
        md_master_rows_free(rows);
        serve_error(sc, 500);
        return;
    }

    String_Builder *sb = &sc->body;
    sb->count = 0;
    const char *md_path = temp_sprintf("%.*s", (int)sc->uri.count, sc->uri.data);
    String_View page_query = sc->query_string;
    const char *page_base = md_path;
    const char *page_container = "mc-tbody";
    const char *nojs_url;
    if (sc->query_string.count) {
        nojs_url = temp_sprintf("%s?%.*s&nojs=1", md_path,
                                 (int)sc->query_string.count,
                                 sc->query_string.data);
    } else {
        nojs_url = temp_sprintf("%s?nojs=1", md_path);
    }

    if (!fragment) {
        render_page_header(sb, tr(config->title, config->title), md_path);
    }
#include "build/h_to_html/component/master_child.h"
    if (!fragment) {
        render_page_footer(sb);
    }
    md_form_cols_free(&form_cols);
    md_master_rows_free(rows);
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}
