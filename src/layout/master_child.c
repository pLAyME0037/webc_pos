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

// Tables that live in the isolated geo database (Phase 7). The engine keeps
// two handles when a page mixes primary rows with geo lookups (e.g. users
// -> village_id); geo pages run their master/child queries on the geo handle.
static bool md_table_is_geo(const char *table) {
    if (!table) return false;
    return strcmp(table, "provinces") == 0
        || strcmp(table, "districts") == 0
        || strcmp(table, "communes") == 0
        || strcmp(table, "villages") == 0
        || strcmp(table, "v_geo_hierarchy") == 0;
}

static bool md_col_uses_geo(const MD_Column *col) {
    if (!col) return false;
    if (md_table_is_geo(col->fk_table)) return true;
    if (col->chain) {
        for (size_t i = 0; i < col->chain_count; ++i) {
            if (md_table_is_geo(col->chain[i].table)) return true;
        }
    }
    if (col->subcols) {
        for (size_t i = 0; i < col->subcol_count; ++i) {
            if (md_col_uses_geo(&col->subcols[i])) return true;
        }
    }
    return false;
}

static bool md_config_needs_geo(const MD_MasterConfig *config) {
    if (!config) return false;
    if (md_table_is_geo(config->table)) return true;
    for (size_t i = 0; i < config->cols.count; ++i) {
        if (md_col_uses_geo(&config->cols.items[i])) return true;
    }
    for (size_t t = 0; t < config->children_count; ++t) {
        const MD_ChildTab *ct = &config->children[t];
        if (md_table_is_geo(ct->table)) return true;
        for (size_t i = 0; i < ct->cols.count; ++i) {
            if (md_col_uses_geo(&ct->cols.items[i])) return true;
        }
    }
    return false;
}

// Query-param prefix for a child window (page/per_page): derived from the
// child's URL so renaming a table (notes -> notes_demo) never breaks the
// links already in templates, tests and bookmarks.
const char *md_child_page_prefix(const MD_ChildTab *ct) {
    if (ct->page_name && ct->page_name[0]) return ct->page_name;
    return ct->table;
}

// ---- Phase 5: soft-delete / restore cascades ----------------------------
// C replacements for the old trg_soft_del_* / trg_restore_* trigger bodies.
// One entry per parent table, keyed by the audit table name the
// SERVE_SOFT_DELETE macro passes; every kid lists its FK column. Recursive
// parents (org_units, categories) walk the subtree in C so all dialects get
// the chain SQLite used to produce from triggers. Unknown tables no-op.

typedef struct {
    const char *table;   // child table to stamp/unstamp
    const char *fk;      // child FK column pointing at the parent row
} MD_CascadeKid;

typedef struct {
    const char *table;      // parent table (audit table name)
    const char *pk;         // parent primary key column
    const char *self_link;  // non-NULL: tree column -> subtree walk
    MD_CascadeKid kids[4];
    size_t kid_count;
} MD_Cascade;

static const MD_Cascade md_cascades[] = {
    { "org_units", "id", "parent_id", {
        { "org_units", "id" },          
        { "users", "org_unit_id" },
        { "staff", "org_unit_id" },
        { "inventory_stocks", "org_unit_id" },
    }, 4 },
    { "users", "id", NULL, {
        { "user_roles", "user_id" },
        { "system_alerts", "user_id" },
        { "customer_interactions", "user_id" },
        { "product_reviews", "user_id" },
    }, 4 },
    { "products", "id", NULL, {
        { "product_variants", "product_id" },
        { "inventory_stocks", "product_id" },
        { "product_images", "product_id" },
        { "product_reviews", "product_id" },
    }, 4 },
    { "categories", "id", "parent_id", {
        { "categories", "id" },
        { "products", "category_id" },
    }, 2 },
    { "languages", "id", NULL, {
        { "translations", "language_id" },
    }, 1 },
    { "customers", "id", NULL, {
        { "users", "customer_id" },
        { "customer_interactions", "customer_id" },
    }, 2 },
    { "roles", "id", NULL, {
        { "role_permissions", "role_id" },
        { "user_roles", "role_id" },
    }, 2 },
    { "provinces", "id", NULL, {
        { "districts", "province_id" },
    }, 1 },
    { "districts", "id", NULL, {
        { "communes", "district_id" },
    }, 1 },
    { "communes", "id", NULL, {
        { "villages", "commune_id" },
    }, 1 },
};

static const MD_Cascade *md_cascade_find(const char *table) {
    if (!table) return NULL;
    for (size_t i = 0; i < sizeof md_cascades / sizeof md_cascades[0]; ++i) {
        if (strcmp(md_cascades[i].table, table) == 0) return &md_cascades[i];
    }
    return NULL;
}

// Row ids one cascade covers: the row itself, or (tree parents) its whole
// subtree. Returns a malloc'd array of temp-strdup'd strings; free the
// array only.
static bool md_cascade_subtree(db_t *db, const MD_Cascade *e, const char *root,
                               char ***out_ids, size_t *out_count) {
    *out_ids = NULL;
    *out_count = 0;
    if (!e->self_link) {
        char **ids = malloc(sizeof *ids);
        if (!ids) return false;
        ids[0] = temp_strdup(root);
        *out_ids = ids;
        *out_count = 1;
        return true;
    }
    // Load the tree once (org units / categories are small) and walk it in
    // memory: portable, no dialect-specific recursive UPDATE.
    size_t cap = 0, n = 0;
    char **all = NULL, **link = NULL;
    char q[256];
    snprintf(q, sizeof q, "SELECT %s, COALESCE(%s, '') FROM %s;",
             e->pk, e->self_link, e->table);
    sql_stmt st = {0};
    bool ok = sql_prepare(db, q, &st);
    while (ok && sql_step(&st) == SQL_ROW) {
        const char *id = sql_col_text(&st, 0);
        const char *lk = sql_col_text(&st, 1);
        if (!id) continue;
        if (n == cap) {
            size_t ncap = cap ? cap * 2 : 16;
            char **na = realloc(all, ncap * sizeof *na);
            if (!na) {
                ok = false;
                break;
            }
            all = na;
            char **nl = realloc(link, ncap * sizeof *nl);
            if (!nl) {
                ok = false;
                break;
            }
            link = nl;
            cap = ncap;
        }
        // sql_col_text points into the statement: copy before the next step.
        all[n] = temp_strdup(id);
        link[n] = temp_strdup(lk ? lk : "");
        ++n;
    }
    sql_finalize(&st);
    if (!ok) { free(all); free(link); return false; }

    size_t scap = 8, sn = 0;
    char **sub = malloc(scap * sizeof *sub);
    if (!sub) { free(all); free(link); return false; }
    sub[sn++] = temp_strdup(root);
    for (size_t i = 0; i < sn; ++i) {
        for (size_t j = 0; j < n; ++j) {
            if (strcmp(link[j], sub[i]) != 0) continue;
            bool seen = false;
            for (size_t k = 0; k < sn; ++k) {
                if (strcmp(sub[k], all[j]) == 0) { seen = true; break; }
            }
            if (seen) continue;   // cycle guard on parent_id
            if (sn == scap) {
                scap *= 2;
                char **ns = realloc(sub, scap * sizeof *ns);
                if (!ns) { free(all); free(link); free(sub); return false; }
                sub = ns;
            }
            sub[sn++] = temp_strdup(all[j]);
        }
    }
    free(all);
    free(link);
    *out_ids = sub;
    *out_count = sn;
    return true;
}

// Stamp (or unstamp) every kid row of one parent row, then recurse into
// kid tables that are parents themselves - the chain the SQLite triggers
// produced by firing on their own writes. `stamp` is the parent's
// deleted_at: soft reads it after soft_delete_*, restore before
// restore_* (the triggers copied NEW.deleted_at / matched OLD.deleted_at).
static bool md_cascade_row(db_t *db, const MD_Cascade *e, const char *row_id,
                           const char *stamp, bool restore, int depth) {
    if (depth > 8) return true;   // parent_id cycle guard
    char **sub = NULL;
    size_t nsub = 0;
    if (!md_cascade_subtree(db, e, row_id, &sub, &nsub)) return false;
    bool ok = true;
    for (size_t si = 0; si < nsub && ok; ++si) {
        const char *sid = sub[si];
        for (size_t k = 0; k < e->kid_count && ok; ++k) {
            const char *kt = e->kids[k].table;
            const char *fk = e->kids[k].fk;
            bool self_kid = strcmp(kt, e->table) == 0;
            char q[320];
            // Collect first on restore: deleted_at = stamp is what marks
            // the rows the original delete stamped (an individually
            // trashed kid keeps its own, different stamp). On soft delete
            // the rows are not stamped yet, so collect after the UPDATE.
            char **hits = NULL;
            size_t nhits = 0, hcap = 0;
            if (restore) {
                snprintf(q, sizeof q,
                         "SELECT id FROM %s WHERE %s = ? AND deleted_at = ?;",
                         kt, fk);
                sql_stmt st = {0};
                if (sql_prepare(db, q, &st)
                    && sql_bind(&st, 1, SQL_SV(sv_from_cstr(sid)))
                    && sql_bind(&st, 2, SQL_SV(sv_from_cstr(stamp)))) {
                    while (sql_step(&st) == SQL_ROW) {
                        const char *rid = sql_col_text(&st, 0);
                        if (!rid) continue;
                        if (nhits == hcap) {
                            size_t ncap = hcap ? hcap * 2 : 8;
                            char **nh = realloc(hits, ncap * sizeof *nh);
                            if (!nh) { ok = false; break; }
                            hits = nh; hcap = ncap;
                        }
                        hits[nhits++] = temp_strdup(rid);
                    }
                } else {
                    ok = false;
                }
                sql_finalize(&st);
                if (!ok) { free(hits); break; }
                snprintf(q, sizeof q,
                         "UPDATE %s SET deleted_at = NULL "
                         "WHERE %s = ? AND deleted_at = ?;",
                         kt, fk);
                ok = sql_prepare(db, q, &st)
                  && sql_bind(&st, 1, SQL_SV(sv_from_cstr(sid)))
                  && sql_bind(&st, 2, SQL_SV(sv_from_cstr(stamp)))
                  && sql_final_step(&st);
                sql_finalize(&st);
            } else {
                snprintf(q, sizeof q,
                         "UPDATE %s SET deleted_at = ? "
                         "WHERE %s = ? AND deleted_at IS NULL;",
                         kt, fk);
                sql_stmt st = {0};
                ok = sql_prepare(db, q, &st)
                  && sql_bind(&st, 1, SQL_SV(sv_from_cstr(stamp)))
                  && sql_bind(&st, 2, SQL_SV(sv_from_cstr(sid)))
                  && sql_final_step(&st);
                sql_finalize(&st);
                if (!ok) break;
                snprintf(q, sizeof q,
                         "SELECT id FROM %s WHERE %s = ? AND deleted_at = ?;",
                         kt, fk);
                if (sql_prepare(db, q, &st)
                    && sql_bind(&st, 1, SQL_SV(sv_from_cstr(sid)))
                    && sql_bind(&st, 2, SQL_SV(sv_from_cstr(stamp)))) {
                    while (sql_step(&st) == SQL_ROW) {
                        const char *rid = sql_col_text(&st, 0);
                        if (!rid) continue;
                        if (nhits == hcap) {
                            size_t ncap = hcap ? hcap * 2 : 8;
                            char **nh = realloc(hits, ncap * sizeof *nh);
                            if (!nh) { ok = false; break; }
                            hits = nh; hcap = ncap;
                        }
                        hits[nhits++] = temp_strdup(rid);
                    }
                } else {
                    ok = false;
                }
                sql_finalize(&st);
                if (!ok) { free(hits); break; }
            }
            // The subtree walk already covered a self-kid's descendants.
            const MD_Cascade *ke = self_kid ? NULL : md_cascade_find(kt);
            if (ok && ke) {
                for (size_t h = 0; h < nhits && ok; ++h) {
                    ok = md_cascade_row(db, ke, hits[h], stamp, restore,
                                        depth + 1);
                }
            }
            free(hits);
        }
    }
    free(sub);
    return ok;
}

// Shared entry: read the parent's stamp (still set in both directions at
// call time), then run the registry for that table.
static bool md_cascade_run(db_t *db, const char *table, String_View id,
                           bool restore) {
    const MD_Cascade *e = md_cascade_find(table);
    if (!e) return true;   // tables outside the registry never cascaded
    const char *row_id = temp_sprintf("%.*s", (int) id.count, id.data);
    char stamp[64] = {0};
    char q[256];
    snprintf(q, sizeof q, "SELECT deleted_at FROM %s WHERE %s = ?;",
             e->table, e->pk);
    sql_stmt st = {0};
    Sql_Step rc = SQL_DONE;
    if (sql_prepare(db, q, &st)
        && sql_bind(&st, 1, SQL_SV(sv_from_cstr(row_id)))) {
        rc = sql_step(&st);
    } else {
        rc = SQL_ERROR;
    }
    if (rc == SQL_ROW) {
        const char *s = sql_col_text(&st, 0);
        if (s) snprintf(stamp, sizeof stamp, "%s", s);
    }
    sql_finalize(&st);
    if (rc == SQL_ERROR) return false;
    if (rc != SQL_ROW || !stamp[0]) return true;   // nothing to propagate
    return md_cascade_row(db, e, row_id, stamp, restore, 0);
}

bool md_soft_delete_cascade(db_t *db, const char *table, String_View id) {
    return md_cascade_run(db, table, id, false);
}

bool md_restore_cascade(db_t *db, const char *table, String_View id) {
    return md_cascade_run(db, table, id, true);
}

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
		for (size_t pi = 0; pi < row->pivot_count; ++pi) {
			free(row->pivots[pi].vals);
		}
		free(row->pivots);
        if (row->children) {
            for (size_t ci = 0; ci < row->children_count; ++ci) {
                MD_ChildRows *crows = &row->children[ci];
                for (size_t j = 0; j < crows->count; ++j) {
                    free(crows->items[j].values);
                    free(crows->items[j].disp);
					for (size_t pi = 0; pi < crows->items[j].pivot_count; ++pi) {
						free(crows->items[j].pivots[pi].vals);
					}
					free(crows->items[j].pivots);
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
    return temp_strdup(val ? val : "");
}

static const char *md_col_sql(const MD_Column *col) {
	if (md_col_type(col) == COL_TYPE_PIVOT) {
		return "''";
	}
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

static const char *md_child_where(const MD_ChildTab *child, bool show_deleted) {
    const char *trash = "";
    if (show_deleted) trash = " AND deleted_at IS NOT NULL";
    else trash = " AND deleted_at IS NULL";
    if (!child->soft_delete) trash = "";

    const char *where_fk = NULL;
    if (child->fk_subquery != NULL) { where_fk = child->fk_subquery; }
    else { where_fk = temp_sprintf("%s = ?", child->fk_column); }
    return temp_sprintf("%s%s", where_fk, trash);
}

static bool count_child_rows(db_t              *db,
                             const MD_ChildTab *child,
                             const char        *master_id,
                             bool               show_deleted,
                             size_t            *out)
{
    const char *where = md_child_where(child, show_deleted);
    char *sql = temp_sprintf("SELECT count(*) FROM %s WHERE %s;",
                             child->table, where);
    sql_stmt stmt = {0};
    if (!sql_prepare_bind(db, sql, &stmt, SQL_SV(sv_from_cstr(master_id)))) {
        return false;
    }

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
    const char *where = md_child_where(child, show_deleted);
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
    if (!sql_prepare_bind(db, sql, &stmt, SQL_SV(sv_from_cstr(master_id)))) {
        return false;
    }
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
static void md_col_load_options(db_t *db, db_t *geo_db, MD_Column *col,
                                const char *self_table, int soft_delete) {
    if (col == NULL) return;
    if (col->subcols != NULL && col->subcol_count > 0) {
        for (size_t p = 0; p < col->subcol_count; ++p) {
            md_col_load_options(db, geo_db, &col->subcols[p], self_table,
                                soft_delete);
        }
        return;
    }
    if (md_col_fk_cascade(col) && md_col_type(col) != COL_TYPE_INPUT_SELECT) return;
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
    db_t *lookup_db = db;
    if (md_id_backed(col) && md_table_is_geo(col->fk_table)) {
        lookup_db = geo_db;
    }
    if (!lookup_db) return;
    sql_stmt stmt = {0};
    if (!sql_prepare(lookup_db, sql, &stmt)) {
        return;
    }
    MD_Option *items = NULL;
    size_t count = 0, cap = 0;
    Sql_Step ret;
    for (ret = sql_step(&stmt); ret == SQL_ROW; ret = sql_step(&stmt)) {
        if (count == cap) {
           size_t next_cap = 8;
           if (cap != 0) next_cap = cap * 2;
           MD_Option *grown = realloc(items, next_cap * sizeof(MD_Option));
           if (!grown) {
               sql_finalize(&stmt);
               free(items);
               return;
           }
           items = grown;
           cap = next_cap;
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
static const char *md_fk_display(db_t *db, db_t *geo_db, const MD_Column *col,
                                 const char *id) {
    if (!md_id_backed(col) || !id || !id[0]) return id;
    for (size_t i = 0; i < col->opt_count; ++i) {
        if (strcmp(id, col->opt[i].id) == 0) return col->opt[i].label;
    }
    db_t *lookup_db = md_table_is_geo(col->fk_table) ? geo_db : db;
    if (!lookup_db || !col->fk_label) return id;
    char *sql = temp_sprintf("SELECT %s FROM %s WHERE id = ?;",
                             col->fk_label, col->fk_table);
    sql_stmt stmt = {0};
    if (!sql_prepare_bind(lookup_db, sql, &stmt, SQL_SV(sv_from_cstr(id)))) {
        return id;
    }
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
static void md_implode_chain(db_t *db, db_t *geo_db, MD_MasterRow *row,
                             const MD_Column *col, const char *id)
{
    if (col->fk_table == NULL || col->fk_label == NULL ||
        col->chain == NULL || col->chain_count == 0 ||
        id == NULL || id[0] == '\0') return;
    bool chain_geo = md_table_is_geo(col->fk_table);
    for (size_t ci = 0; ci < col->chain_count; ++ci) {
        if (md_table_is_geo(col->chain[ci].table)) chain_geo = true;
    }
    db_t *lookup_db = chain_geo ? geo_db : db;
    if (!lookup_db) return;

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
    sb_append_cstr(&sql, " WHERE t0.id = ?;");
    sb_append_null(&sql);

    sql_stmt stmt = {0};
    if (sql_prepare_bind(lookup_db, sql.items, &stmt, SQL_SV(sv_from_cstr(id)))) {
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

static bool md_pivot_load_dims(db_t *db, const MD_Pivot_Def *p,
							   MD_Pivot_Dim **out, size_t *out_n) {
	*out = NULL;
	*out_n = 0;
	if (db == NULL || p == NULL || p->dim_table == NULL) {
		return true;
	}
	String_Builder sql = {0};
	sb_appendf(&sql, "SELECT id, %s, %s FROM %s WHERE 1=1",
			   p->dim_code_col, p->dim_label_col, p->dim_table);
	if (p->dim_where != NULL && p->dim_where[0] != '\0') {
		sb_appendf(&sql, " AND (%s)", p->dim_where);
	}
	if (p->soft_delete) {
		sb_append_cstr(&sql, " AND deleted_at IS NULL");
	}
	sb_appendf(&sql, " ORDER BY %s ASC;", p->dim_code_col);
	sb_append_null(&sql);

	sql_stmt st = {0};
	if (!sql_prepare(db, sql.items, &st)) {
		sb_free(sql);
		return false;
	}
	sb_free(sql);

	MD_Pivot_Dim *items = NULL;
	size_t n = 0;
	size_t cap = 0;
	Sql_Step rc = SQL_DONE;
	while ((rc = sql_step(&st)) == SQL_ROW) {
		const char *id = sql_col_text(&st, 0);
		const char *code = sql_col_text(&st, 1);
		const char *label = sql_col_text(&st, 2);
		if (id == NULL || code == NULL || code[0] == '\0') {
			continue;
		}
		if (n == cap) {
			size_t next_cap = 8;
			if (cap != 0) next_cap = cap * 2;
			MD_Pivot_Dim *grown = realloc(items, next_cap * sizeof(*grown));
			if (grown == NULL) {
				free(items);
				sql_finalize(&st);
				return false;
			}
			items = grown;
			cap = next_cap;
		}
		snprintf(items[n].id, sizeof(items[n].id), "%s", id);
		snprintf(items[n].code, sizeof(items[n].code), "%s", code);
		snprintf(items[n].label, sizeof(items[n].label), "%s",
				 label != NULL ? label : code);
		++n;
	}
	sql_finalize(&st);
	if (rc != SQL_DONE) {
		free(items);
		return false;
	}
	*out = items;
	*out_n = n;
	return true;
}

static bool md_pivot_fill_row(db_t *db, const MD_Column *col, size_t col_idx,
							  const MD_Pivot_Dim *dims, size_t dim_count,
							  const char *group_val, bool show_deleted,
							  MD_Row_Pivot **pivots, size_t *pivot_count) {
	if (col->pivot == NULL || dim_count == 0 || group_val == NULL) {
		return true;
	}
	const MD_Pivot_Def *p = col->pivot;
	char **vals = calloc(dim_count, sizeof(char *));
	if (vals == NULL) {
		return false;
	}

	const char *del_sql = "";
	if (p->soft_delete) {
		if (show_deleted) del_sql = " AND deleted_at IS NOT NULL";
		else del_sql = " AND deleted_at IS NULL";
	}
	char *q = temp_sprintf("SELECT %s, %s FROM %s WHERE %s = ?%s;",
						   p->dim_fk_col, p->val_col, p->table,
						   p->group_col, del_sql);
	sql_stmt st = {0};
	if (sql_prepare_bind(db, q, &st, SQL_SV(sv_from_cstr(group_val)))) {
		while (sql_step(&st) == SQL_ROW) {
			const char *did = sql_col_text(&st, 0);
			const char *val = sql_col_text(&st, 1);
			if (did == NULL || val == NULL) {
				continue;
			}
			for (size_t i = 0; i < dim_count; ++i) {
				if (strcmp(dims[i].id, did) == 0) {
					vals[i] = temp_strdup(val);
					break;
				}
			}
		}
		sql_finalize(&st);
	}

	MD_Row_Pivot *grown = realloc(*pivots, (*pivot_count + 1) * sizeof(*grown));
	if (grown == NULL) {
		free(vals);
		return false;
	}
	*pivots = grown;
	(*pivots)[*pivot_count] = (MD_Row_Pivot) {
		.col_idx = col_idx,
		.dims = dims,
		.dim_count = dim_count,
		.vals = vals,
	};
	(*pivot_count) += 1;
	return true;
}
static void md_form_cols_free(MD_FormCols *form_col) {
    if (form_col->items != NULL) {
        for (size_t i = 0; i < form_col->count; ++i) {
            if (form_col->items[i].items != NULL) {
                free(form_col->items[i].items);
            }
            free(form_col->items[i].pivot_dims);
        }
        free(form_col->items);
        form_col->items    = NULL;
        form_col->count    = 0;
        form_col->capacity = 0;
    }
}

static bool md_form_cols_load(db_t *db, db_t *geo_db,
                              const MD_MasterConfig *config,
                              bool lazy_cascade, MD_FormCols *out) {
    for (size_t i = 0; i < config->cols.count; ++i) {
        MD_FormCol fc = {
            .col = &config->cols.items[i]
        };
        if (fc.col->subcols != NULL && fc.col->subcol_count > 0) {
            for (size_t p = 0; p < fc.col->subcol_count; ++p) {
                md_col_load_options(db, geo_db, &fc.col->subcols[p],
                                    config->table, config->soft_delete);
            }
		} else if (md_col_type(fc.col) == COL_TYPE_PIVOT && fc.col->pivot != NULL) {
			if (!md_pivot_load_dims(db, fc.col->pivot,
									&fc.pivot_dims, &fc.pivot_dim_count)) {
				return false;
			}
        } else if (md_id_backed(fc.col) && fc.col->fk_label != NULL) {
            bool skip_cascade = false;
            if (md_col_fk_cascade(fc.col) && lazy_cascade) {
                skip_cascade = true;
            }
            if (!skip_cascade) {
                db_t *lookup_db = md_table_is_geo(fc.col->fk_table)
                    ? geo_db : db;
                if (!lookup_db) return false;
                char *sql = temp_sprintf("SELECT id, %s FROM %s%s ORDER BY %s ASC;",
                        fc.col->fk_label, fc.col->fk_table,
                        md_fk_options_where(fc.col), fc.col->fk_label);
                sql_stmt stmt = {0};
                if (!sql_prepare(lookup_db, sql, &stmt)) {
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
    /* Flat bind list in placeholder order. Filled while md_where emits the
     * SQL (token patterns, FK labels, and cross-DB geo key ids). */
    const char  **binds;
    size_t        bind_count;
    size_t        bind_capacity;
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
        for (size_t i = 0; i < tok.count; ++i) {
            char ch = tok.data[i];
            if (ch == '!' || ch == '%' || ch == '_') {
                sb_append_buf(&pat, "!", 1);
            }
            sb_append_buf(&pat, &ch, 1);
        }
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

// CAST keeps LIKE type-safe on numeric (and any) columns;
static void md_append_like_cast(String_Builder *sb, db_t *db, const char *expr) {
    const char *t = "TEXT"; 
    if (db && db->drv && db->drv->meta.cast_text_type) {
        t = db->drv->meta.cast_text_type;
    }
    sb_append_cstr(sb, "CAST(");
    sb_append_cstr(sb, expr);
    sb_appendf(sb, " AS %s) LIKE ", t);
}

static void md_search_add_bind(MD_Search *s, const char *val) {
    if (!s || !val) return;
    if (s->bind_count == s->bind_capacity) {
        size_t next = s->bind_capacity ? s->bind_capacity * 2 : 32;
        const char **grown = realloc(s->binds, next * sizeof(*grown));
        if (!grown) return;
        s->binds = grown;
        s->bind_capacity = next;
    }
    s->binds[s->bind_count++] = val;
}

// Emit one column condition for one token pattern and record every bind in
// emission order. FK columns normally compare their raw id and an EXISTS
// against the FK table's label. When the FK table lives in the isolated geo
// DB and the master table does not, a cross-db EXISTS is impossible: collect
// the matching geo ids in C and emit a bound IN (...) list instead.
static void md_append_col_search(String_Builder *cond, db_t *db, db_t *geo_db,
                                 const char *table_name,
                                 const MD_Column *col, const char *pattern,
                                 MD_Search *search)
{
    bool plain_fk_lbl = col->fk_label != NULL
        && strchr(col->fk_label, '(') == NULL
        && strchr(col->fk_label, ' ') == NULL;
    if (md_id_backed(col) && plain_fk_lbl) {
        bool fk_geo = md_table_is_geo(col->fk_table);
        bool table_geo = md_table_is_geo(table_name);
        if (fk_geo && !table_geo) {
            sb_append_cstr(cond, "(");
            md_append_like_cast(cond, db, col->name);
            sb_append_cstr(cond, "? ESCAPE '!'");
            md_search_add_bind(search, pattern);
            if (geo_db) {
                char *q = temp_sprintf("SELECT id FROM %s WHERE %s",
                    col->fk_table,
                    col->fk_no_soft_delete ? "" : "deleted_at IS NULL AND ");
                const char *t = "TEXT";
                if (geo_db->drv && geo_db->drv->meta.cast_text_type) {
                    t = geo_db->drv->meta.cast_text_type;
                }
                String_Builder qb = {0};
                sb_append_cstr(&qb, q);
                sb_appendf(&qb, "CAST(%s AS %s) LIKE ? ESCAPE '!' LIMIT 500;",
                           col->fk_label, t);
                sb_append_null(&qb);
                sql_stmt st = {0};
                if (sql_prepare_bind(geo_db, qb.items, &st,
                                     SQL_SV(sv_from_cstr(pattern)))) {
                    String_Builder ids = {0};
                    size_t nids = 0;
                    while (sql_step(&st) == SQL_ROW) {
                        const char *id = sql_col_text(&st, 0);
                        if (!id || !id[0]) continue;
                        if (nids++ > 0) sb_append_cstr(&ids, ", ");
                        sb_append_cstr(&ids, "?");
                        md_search_add_bind(search, temp_strdup(id));
                    }
                    sql_finalize(&st);
                    if (nids > 0) {
                        sb_append_cstr(cond, " OR ");
                        sb_append_cstr(cond, col->name);
                        sb_append_cstr(cond, " IN (");
                        sb_append_buf(cond, ids.items, ids.count);
                        sb_append_cstr(cond, ")");
                    }
                    sb_free(ids);
                }
                sb_free(qb);
            }
            sb_append_cstr(cond, ")");
            return;
        }
        sb_append_cstr(cond, "(");
        md_append_like_cast(cond, db, col->name);
        sb_append_cstr(cond, "? ESCAPE '!'");
        md_search_add_bind(search, pattern);
        sb_append_cstr(cond, " OR EXISTS (SELECT 1 FROM ");
        sb_append_cstr(cond, col->fk_table);
        sb_append_cstr(cond, " mdq WHERE ");
        if (!col->fk_no_soft_delete) {
            sb_append_cstr(cond, "mdq.deleted_at IS NULL AND ");
        }
        sb_append_cstr(cond, "mdq.id = ");
        sb_append_cstr(cond, table_name);
        sb_append_cstr(cond, ".");
        sb_append_cstr(cond, col->name);
        sb_append_cstr(cond, " AND ");
        md_append_like_cast(cond, db, temp_sprintf("mdq.%s", col->fk_label));
        sb_append_cstr(cond, "? ESCAPE '!'");
        md_search_add_bind(search, pattern);
        sb_append_cstr(cond, "))");
	} else if (md_col_type(col) == COL_TYPE_PIVOT && col->pivot != NULL) {
		const MD_Pivot_Def *p = col->pivot;
		sb_append_cstr(cond, "EXISTS (SELECT 1 FROM ");
		sb_append_cstr(cond, p->table);
		sb_append_cstr(cond, " mdp WHERE mdp.");
		sb_append_cstr(cond, p->group_col);
		sb_append_cstr(cond, " = ");
		sb_append_cstr(cond, table_name);
		sb_append_cstr(cond, ".");
		sb_append_cstr(cond, p->group_col);
		if (p->soft_delete) {
			sb_append_cstr(cond, " AND mdp.deleted_at IS NULL");
		}
		sb_append_cstr(cond, " AND ");
		md_append_like_cast(cond, db, temp_sprintf("mdp.%s", p->val_col));
		sb_append_cstr(cond, "? ESCAPE '!')");
		md_search_add_bind(search, pattern);
    } else {
        md_append_like_cast(cond, db, md_col_sql(col));
        sb_append_cstr(cond, "? ESCAPE '!'");
        md_search_add_bind(search, pattern);
    }
}

// The whole WHERE for one master view: the soft-delete scope plus the
// table search -- each search term emits one parenthesized cell group
// PER TOKEN (LIKE over the scoped column, or every displayed one, and
// for FK columns over the label the cell shows). Token groups are ANDed.
// Returns "" or " WHERE ..."; the flat bind values live on `search` and
// are bound in order by md_bind_search() right after sql_prepare.
static const char *md_where(db_t *db, db_t *geo_db,
                            const MD_MasterConfig *config,
                            bool show_deleted, MD_Search *search,
                            int *nbinds)
{
    if (search) search->bind_count = 0;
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
            int term_start = total_binds;
            for (size_t k = 0; k < term->ntokens; ++k) {
                String_Builder cond = {0};
                const char *pattern = term->tokens[k].data;
                for (size_t ci = 0; ci < config->cols.count; ++ci) {
                    const MD_Column *col = &config->cols.items[ci];
                    if (!md_col_queryable(col)) continue;
                    if (term->col && term->col != col) continue;
                    if (cond.count > 0) sb_append_cstr(&cond, " OR ");
                    if (col->subcols != NULL && col->subcol_count > 0) {
                        sb_append_cstr(&cond, "(");
                        for (size_t p = 0; p < col->subcol_count; ++p) {
                            if (p > 0) sb_append_cstr(&cond, " OR ");
                            md_append_col_search(&cond, db, geo_db,
                                                 config->table,
                                                 &col->subcols[p], pattern,
                                                 search);
                        }
                        sb_append_cstr(&cond, ")");
                    } else {
                        md_append_col_search(&cond, db, geo_db, config->table,
                                             col, pattern, search);
                    }
                }
                if (cond.count > 0) {
                    sb_append_cstr(&sb, joiner);
                    sb_append_cstr(&sb, "(");
                    sb_append_buf(&sb, cond.items, cond.count);
                    sb_append_cstr(&sb, ")");
                    joiner = " AND ";
                }
                sb_free(cond);
            }
            search->terms[t].nbinds = (int) (search->bind_count) - term_start;
            total_binds = (int) search->bind_count;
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

// Bind the flat values collected by md_where() to the statement's
// placeholders in emission order.
static bool md_bind_search(sql_stmt *stmt, const MD_Search *search,
                           int nbinds) {
    if (!search) return nbinds == 0;
    if ((int) search->bind_count != nbinds) return false;
    for (size_t i = 0; i < search->bind_count; ++i) {
        if (!sql_bind(stmt, (int) i + 1, SQL_SV(sv_from_cstr(search->binds[i]))))
            return false;
    }
    return true;
}

static bool md_load_master_with_children(db_t                  *db,
                                         db_t                  *geo_db,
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
	const char *distinct_kw = "";
	if (config->group_by != NULL && config->group_by[0] != '\0') {
		distinct_kw = "DISTINCT ";
	}
	const char *order_clause = "created_at DESC";
	if (config->order_by != NULL && config->order_by[0] != '\0') {
		order_clause = config->order_by;
	}
	const char *where = md_where(db, geo_db, config, show_deleted, search, &nbinds);
	char *sql = temp_sprintf("SELECT %s%s FROM %s%s ORDER BY %s%s;",
							 distinct_kw, cl.items, config->table,
							 where, order_clause, limit_offset);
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
static bool md_count_masters(db_t *db, db_t *geo_db,
                             const MD_MasterConfig *config,
                             bool show_deleted, MD_Search *search,
                             size_t *out)
{
    int nbinds = 0;
    const char *where = md_where(db, geo_db, config, show_deleted, search,
                                 &nbinds);
	char *sql;
	if (config->group_by != NULL && config->group_by[0] != '\0') {
		sql = temp_sprintf("SELECT count(DISTINCT %s) FROM %s%s;",
						   config->group_by, config->table, where);
	} else {
		sql = temp_sprintf("SELECT count(*) FROM %s%s;",
						   config->table, where);
	}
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
    db_t *db = db_acquire(DB_PRIMARY);
    if (!db) {
        serve_error(sc, 500);
        return;
    }
    db_t *geo_db = NULL;
    if (md_config_needs_geo(config)) {
        geo_db = db_acquire_mode(DB_GEO, DB_ACCESS_RO);
        if (!geo_db) {
            db_release(db);
            serve_error(sc, 500);
            return;
        }
    }
    db_t *data_db = md_table_is_geo(config->table) ? geo_db : db;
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
    if (!md_count_masters(data_db, geo_db, config, show_deleted, &search, &page_info.total)) {
        db_release(db);
        if (geo_db) db_release(geo_db);
        serve_error(sc, 500);
        return;
    }
    page_info_finish(&page_info, page_info.total);

    size_t trash_total = 0;
    if (config->soft_delete) {
        md_count_masters(data_db, geo_db, config, true, NULL, &trash_total);
    }

    size_t child_slot_count = 1;
    if (config->children_count > 0) {
        child_slot_count = config->children_count;
    }
    Page_Info child_pages[child_slot_count];
    for (size_t ti = 0; ti < config->children_count; ++ti) {
        const char *c_prefix  = md_child_page_prefix(&config->children[ti]);
        const char *c_page_key = temp_sprintf("%s_page", c_prefix);
        const char *c_per_key  = temp_sprintf("%s_per_page", c_prefix);
        page_info_parse(&child_pages[ti], sc->query_string, c_page_key, c_per_key);
    }

    MD_MasterRows *rows = md_master_rows_new();
    MD_FormCols form_cols = {0};
    bool ok = md_load_master_with_children(data_db, geo_db, config, rows,
                                           &page_info, child_pages,
                                           show_deleted, &search)
              && md_form_cols_load(data_db, geo_db, config, lazy_cascade,
                                   &form_cols);
	typedef struct {
		MD_Pivot_Dim *dims;
		size_t        count;
	} Child_Pivot_Cache;

	Child_Pivot_Cache **child_pivots = NULL;

    if (ok) {
        for (size_t i = 0; i < config->cols.count; ++i) {
            md_col_load_options(data_db, geo_db, &config->cols.items[i],
                                config->table, config->soft_delete);
        }
        for (size_t ti = 0; ti < config->children_count; ++ti) {
            for (size_t cci = 0; cci < config->children[ti].cols.count; ++cci) {
                md_col_load_options(data_db, geo_db,
                                    &config->children[ti].cols.items[cci],
                                    config->children[ti].table,
                                    config->children[ti].soft_delete);
            }
        }
		if (config->children_count > 0) {
			child_pivots = calloc(config->children_count, sizeof(*child_pivots));
			for (size_t ti = 0; child_pivots && ti < config->children_count; ++ti) {
				const MD_ChildTab *ct = &config->children[ti];
				if (ct->cols.count == 0) continue;
				child_pivots[ti] = calloc(ct->cols.count, sizeof(**child_pivots));
				if (!child_pivots[ti]) continue;
				for (size_t cci = 0; cci < ct->cols.count; ++cci) {
					const MD_Column *ccol = &ct->cols.items[cci];
					if (md_col_type(ccol) == COL_TYPE_PIVOT && ccol->pivot != NULL) {
						(void)md_pivot_load_dims(data_db, ccol->pivot,
												 &child_pivots[ti][cci].dims,
												 &child_pivots[ti][cci].count);
					}
				}
			}
		}
        for (size_t ri = 0; ri < rows->count; ++ri) {
            MD_MasterRow *r = &rows->items[ri];
            for (size_t ci = 0; ci < config->cols.count; ++ci) {
                const MD_Column *col = &config->cols.items[ci];
				if (md_col_type(col) == COL_TYPE_PIVOT && col->pivot != NULL) {
					(void)md_pivot_fill_row(data_db, col, ci,
											form_cols.items[ci].pivot_dims,
											form_cols.items[ci].pivot_dim_count,
											r->id, show_deleted,
											&r->pivots, &r->pivot_count);
					continue;
				}
				if (col->subcols != NULL && col->subcol_count > 0) {
                    for (size_t p = 0; p < col->subcol_count; ++p) {
                        const MD_Column *scol = &col->subcols[p];
                        size_t slot = md_col_slot(config->cols.items, ci) + p;
                        if (md_col_type(scol) == COL_TYPE_DATE) {
                            r->disp[slot] = (char *)md_date_human(r->values[slot]);
                        } else if (md_col_type(scol) == COL_TYPE_TIME) {
                            r->disp[slot] = (char *)md_time_input(r->values[slot]);
                        } else if (md_id_backed(scol)) {
                            r->disp[slot] = (char *)md_fk_display(data_db, geo_db, scol, r->values[slot]);
                        }
                    }
                    continue;
                }
                size_t slot = md_col_slot(config->cols.items, ci);
                if (md_col_type(col) == COL_TYPE_DATE) {
                    r->disp[slot] = (char *)md_date_human(r->values[slot]);
                } else if (md_col_type(col) == COL_TYPE_TIME) {
                    r->disp[slot] = (char *)md_time_input(r->values[slot]);
                } else {
                    r->disp[slot] = (char *)md_fk_display(data_db, geo_db, col, r->values[slot]);
                }
            }
            for (size_t ti = 0; ti < config->children_count; ++ti) {
                const MD_ChildTab *ct = &config->children[ti];
                MD_ChildRows *cr = &r->children[ti];
                for (size_t cj = 0; cj < cr->count; ++cj) {
                    for (size_t cci = 0; cci < ct->cols.count; ++cci) {
                        const MD_Column *col = &ct->cols.items[cci];
						if (md_col_type(col) == COL_TYPE_PIVOT && col->pivot != NULL
							&& child_pivots != NULL && child_pivots[ti] != NULL) {
							(void)md_pivot_fill_row(data_db, col, cci,
													child_pivots[ti][cci].dims,
													child_pivots[ti][cci].count,
													cr->items[cj].values[0],
													show_deleted,
													&cr->items[cj].pivots,
													&cr->items[cj].pivot_count);
							continue;
						}
						if (col->subcols != NULL && col->subcol_count > 0) {
                            for (size_t p = 0; p < col->subcol_count; ++p) {
                                const MD_Column *scol = &col->subcols[p];
                                size_t slot = md_col_slot(ct->cols.items, cci) + p;
                                if (md_col_type(scol) == COL_TYPE_DATE) {
                                    cr->items[cj].disp[slot] = (char *)md_date_human(cr->items[cj].values[slot]);
                                } else if (md_col_type(scol) == COL_TYPE_TIME) {
                                    cr->items[cj].disp[slot] = (char *)md_time_input(cr->items[cj].values[slot]);
                                } else if (md_id_backed(scol)) {
                                    cr->items[cj].disp[slot] = (char *)md_fk_display(data_db, geo_db, scol,
                                                                                     cr->items[cj].values[slot]);
                                }
                            }
                            continue;
                        }
                        size_t slot = md_col_slot(ct->cols.items, cci);
                        if (md_col_type(col) == COL_TYPE_DATE) {
                            cr->items[cj].disp[slot] = (char *)md_date_human(cr->items[cj].values[slot]);
                        } else if (md_col_type(col) == COL_TYPE_TIME) {
                            cr->items[cj].disp[slot] = (char *)md_time_input(cr->items[cj].values[slot]);
                        } else {
                            cr->items[cj].disp[slot] = (char *)md_fk_display(data_db, geo_db, col, cr->items[cj].values[slot]);
                        }
                    }
                }
            }
            for (size_t ci = 0; ci < config->cols.count; ++ci) {
                const MD_Column *col = &config->cols.items[ci];
                if (!md_col_fk_cascade(col)) continue;
                md_implode_chain(data_db, geo_db, r, col, r->values[md_col_slot(config->cols.items, ci)]);
            }
        }
    }

    const char *geo_data = NULL;
    if (!nojs) {
        for (size_t i = 0; i < config->cols.count && !geo_data; ++i) {
            if (md_col_fk_cascade(&config->cols.items[i])) {
                geo_data = md_cascade_json(geo_db, rows, config);
            }
        }
    }
    db_release(db);
    if (geo_db) db_release(geo_db);
    if (!ok) {
        md_form_cols_free(&form_cols);
        md_master_rows_free(rows);
        if (child_pivots != NULL) {
            for (size_t ti = 0; ti < config->children_count; ++ti) {
                if (child_pivots[ti] == NULL) continue;
                for (size_t cci = 0; cci < config->children[ti].cols.count; ++cci) {
                    free(child_pivots[ti][cci].dims);
                }
                free(child_pivots[ti]);
            }
            free(child_pivots);
        }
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
#   include "build/h_to_html/component/master_child.h"
    if (!fragment) {
        render_page_footer(sb);
    }
    md_form_cols_free(&form_cols);
    md_master_rows_free(rows);
	if (child_pivots != NULL) {
		for (size_t ti = 0; ti < config->children_count; ++ti) {
			if (child_pivots[ti] == NULL) continue;
			for (size_t cci = 0; cci < config->children[ti].cols.count; ++cci) {
				free(child_pivots[ti][cci].dims);
			}
			free(child_pivots[ti]);
		}
		free(child_pivots);
	}
    http_render_response(sc, 200, "text/html", sb_to_sv(*sb));
}
