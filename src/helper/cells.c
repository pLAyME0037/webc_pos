#define NOB_STRIP_PREFIX
#include "third_party/nob/nob.h"

#include <time.h>
#include "src/platform/platform.h"

#include "cells.h"
#include "src/http/serve.h"

static bool parse_fixed_digits(const char *s, size_t n, int *out) {
    int v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return true;
}

const char *md_date_human(const char *iso) {
    if (iso == NULL || iso[0] == '\0') {
        return "";
    }
    int y, mo, d, h = 0, mi = 0;
    size_t len = strlen(iso);
    if (len < 10 || iso[4] != '-' || iso[7] != '-'
        || !parse_fixed_digits(iso, 4, &y)
        || !parse_fixed_digits(iso + 5, 2, &mo)
        || !parse_fixed_digits(iso + 8, 2, &d)
        || mo < 1 || mo > 12 || d < 1 || d > 31) {
        return iso;
    }
    bool has_time = len >= 16 && iso[13] == ':'
        && parse_fixed_digits(iso + 11, 2, &h)
        && parse_fixed_digits(iso + 14, 2, &mi)
        && h >= 0 && h <= 23 && mi >= 0 && mi <= 59;
    if (has_time) {
        struct tm utc = {0};
        utc.tm_year = y - 1900;
        utc.tm_mon  = mo - 1;
        utc.tm_mday = d;
        utc.tm_hour = h;
        utc.tm_min  = mi;
        utc.tm_isdst = -1;
        time_t ep = timegm(&utc);
        struct tm loc = {0};
        if (ep != (time_t)-1 && localtime_r(&ep, &loc) != NULL) {
            y  = loc.tm_year + 1900;
            mo = loc.tm_mon + 1;
            d  = loc.tm_mday;
            h  = loc.tm_hour;
            mi = loc.tm_min;
        }
    }
    static const char *const mon[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    };
    if (has_time) {
        return temp_sprintf("%02d %s %04d, %02d:%02d",
                            d, mon[mo - 1], y, h, mi);
    }
    return temp_sprintf("%02d %s %04d", d, mon[mo - 1], y);
}

const char *md_date_input(const char *iso) {
    if (iso == NULL || iso[0] == '\0') {
        return "";
    }
    size_t n = strlen(iso);
    if (n < 10) {
        return iso;
    }
    return temp_sprintf("%.10s", iso);
}

/* Best-effort stored time -> 24h "HH:MM". Accepts canonical 24h HH:MM
 * (optionally with seconds) and 12h H:MM/HH:MM AM/PM; anything else is
 * returned untouched so a legacy value is visible rather than silently
 * blanked in an edit form. */
const char *md_time_input(const char *time_str) {
    if (time_str == NULL || time_str[0] == '\0') {
        return "";
    }
    while (*time_str == ' ' || *time_str == '\t') ++time_str;
    char *copy = temp_strdup(time_str);
    size_t len = strlen(copy);
    while (len > 0 && (copy[len - 1] == ' ' || copy[len - 1] == '\t')) {
        copy[--len] = '\0';
    }
    int h = 0, mi = 0;
    const char *p = copy;
    size_t hd = 0;
    while (*p >= '0' && *p <= '9' && hd < 9) {
        h = h * 10 + (*p - '0');
        ++p;
        ++hd;
    }
    if (hd == 0 || *p != ':') return time_str;
    ++p;
    size_t md = 0;
    while (*p >= '0' && *p <= '9' && md < 9) {
        mi = mi * 10 + (*p - '0');
        ++p;
        ++md;
    }
    if (md == 0) return time_str;
    if (p[0] == ':' && p[1] >= '0' && p[1] <= '9'
        && p[2] >= '0' && p[2] <= '9') {
        p += 3;
    }
    char ap = '\0';
    while (*p == ' ' || *p == '\t') ++p;
    if ((p[0] == 'A' || p[0] == 'a' || p[0] == 'P' || p[0] == 'p')
        && (p[1] == 'M' || p[1] == 'm')
        && p[2] == '\0') {
        ap = p[0];
    } else if (p[0] != '\0') {
        return time_str;
    }
    if (ap != '\0') {
        if (h < 1 || h > 12) return time_str;
        if (ap == 'A' || ap == 'a') {
            if (h == 12) h = 0;
        } else if (h != 12) {
            h += 12;
        }
    }
    if (h < 0 || h > 23 || mi < 0 || mi > 59) return time_str;
    return temp_sprintf("%02d:%02d", h, mi);
}

const char *md_cell_part_label(const MD_Column *col, size_t part) {
    if (col == NULL || col->subcols == NULL || part >= col->subcol_count) {
        return "";
    }
    if (col->subcols[part].label != NULL && col->subcols[part].label[0] != '\0') {
        return col->subcols[part].label;
    }
    if (col->subcols[part].name != NULL) {
        return col->subcols[part].name;
    }
    return "";
}

static void cell_render_stack(String_Builder *sb, const MD_Column *col,
                              char *const *values, size_t slot)
{
    static const char *const rank[] = {
        "cat:text-gray-700 font-medium",
        "cat:text-gray-600",
        "cat:text-gray-500",
        "cat:text-gray-400",
    };
    const size_t n = sizeof(rank) / sizeof(rank[0]);
#include "build/h_to_html/component/cell_stack.h"
}

static const char *status_accent(const char *status) {
    if (status != NULL && status[0] != '\0') {
        if (strcmp(status, "ACTIVE") == 0)   return "blue";
        if (strcmp(status, "INACTIVE") == 0) return "peach";
        if (strcmp(status, "SUSPENDED") == 0) return "red";
    }
    return NULL;
}

static void cell_render_avatar(String_Builder *sb, const MD_Column *col,
                               char *const *values, size_t slot)
{
    const char *img = "";
    if (col->subcol_count > 0 && values[slot] != NULL) {
        img = values[slot];
    }
    const char *name = "";
    const char *sub = "";
    const char *status = "";
    if (col->subcol_count >= 5) {
        const char *f = "";
        if (values[slot + 1] != NULL) f = values[slot + 1];
        const char *l = "";
        if (values[slot + 2] != NULL) l = values[slot + 2];
        if (f[0] != '\0' && l[0] != '\0') {
            name = temp_sprintf("%s %s", f, l);
        } else if (f[0] != '\0') {
            name = f;
        } else {
            name = l;
        }
        if (col->subcol_count > 3 && values[slot + 3] != NULL) {
            sub = values[slot + 3];
        }
        if (col->subcol_count > 4 && values[slot + 4] != NULL) {
            status = values[slot + 4];
        }
    } else {
        if (col->subcol_count > 1 && values[slot + 1] != NULL) {
            name = values[slot + 1];
        }
        if (col->subcol_count > 2 && values[slot + 2] != NULL) {
            sub = values[slot + 2];
        }
        if (col->subcol_count > 3 && values[slot + 3] != NULL) {
            status = values[slot + 3];
        }
    }
    const char *accent = status_accent(status);

    const char *ring = "";
    if (accent != NULL) {
        ring = temp_sprintf("ring-2 cat:ring-%s", accent);
    }
    const char *status_cls = "cat:text-gray-500";
    if (accent != NULL) {
        status_cls = temp_sprintf("cat:text-%s", accent);
    }

    char initial_buf[8] = {0};
    const char *initial = initial_buf;
    if (img[0] == '\0' && name[0] != '\0') {
        const unsigned char *p = (const unsigned char *) name;
        size_t n = 1;
        if ((p[0] & 0xE0) == 0xC0)      n = 2;
        else if ((p[0] & 0xF0) == 0xE0) n = 3;
        else if ((p[0] & 0xF8) == 0xF0) n = 4;
        else if (p[0] & 0x80)           n = 1;

        size_t copy_len = sizeof(initial_buf) - 1;
        if (n < copy_len) {
            copy_len = n;
        }
        memcpy(initial_buf, name, copy_len);
    }
#include "build/h_to_html/component/cell_avatar.h"
}

static void cell_render_activity(String_Builder *sb, const MD_Column *col,
                                 char *const *values, size_t slot)
{
    const char *created = values[slot];
    const char *updated = "";
    if (col->subcol_count > 1 && values[slot + 1] != NULL) {
        updated = values[slot + 1];
    }
    const char *deleted = "";
    if (col->subcol_count > 2 && values[slot + 2] != NULL) {
        deleted = values[slot + 2];
    }
    bool wrote = false;
    if (created != NULL && created[0] != '\0') {
        wrote = true;
    } else if (updated != NULL && updated[0] != '\0') {
        if (created == NULL || strcmp(updated, created) != 0) {
            wrote = true;
        }
    } else if (deleted != NULL && deleted[0] != '\0') {
        wrote = true;
    }
#include "build/h_to_html/component/cell_activity.h"
}

static void cell_render_badge(String_Builder *sb, const MD_Column *col,
                              char *const *values, size_t slot)
{
    (void) col;
#include "build/h_to_html/component/cell_badge.h"
}

static void cell_render_diff(String_Builder *sb, const MD_Column *col,
                             char *const *values, size_t slot)
{
#include "build/h_to_html/component/cell_diff.h"
}

const char *md_cell_render(const MD_Column *col, char *const *values, size_t slot) {
    if (col == NULL || col->subcol_count == 0) {
        return "";
    }
    String_Builder sb = {0};
    if (col->style != NULL && strcmp(col->style, "avatar") == 0) {
        cell_render_avatar(&sb, col, values, slot);
    } else if (col->style != NULL && strcmp(col->style, "activity") == 0) {
        cell_render_activity(&sb, col, values, slot);
    } else if (col->style != NULL && strcmp(col->style, "badge") == 0) {
        cell_render_badge(&sb, col, values, slot);
    } else if (col->style != NULL && strcmp(col->style, "diff") == 0) {
        cell_render_diff(&sb, col, values, slot);
    } else {
        cell_render_stack(&sb, col, values, slot);
    }
    sb_append_null(&sb);
    const char *out = temp_strdup(sb.items);
    sb_free(sb);
    return out;
}

static size_t utf8_char_len(unsigned char c) {
	if ((c & 0xE0) == 0xC0) return 2;
	if ((c & 0xF0) == 0xE0) return 3;
	if ((c & 0xF8) == 0xF0) return 4;
	return 1;
}

const char *md_wrap_utf8_lines(const char *s, size_t max_chars) {
	if (s == NULL || s[0] == '\0' || max_chars == 0) {
		return "";
	}
	String_Builder sb = {0};
	const unsigned char *p = (const unsigned char *)s;
	size_t line_chars = 0;
	size_t last_space_out = 0;
	size_t last_space_chars = 0;
	bool has_space = false;

	while (*p != '\0') {
		size_t n = utf8_char_len(*p);
		for (size_t k = 1; k < n; ++k) {
			if (p[k] == '\0') {
				n = k;
				break;
			}
		}
		if (*p == '\n') {
			sb_append_buf(&sb, "\n", 1);
			line_chars = 0;
			has_space = false;
			p += n;
			continue;
		}
		if (*p == ' ' && n == 1) {
			last_space_out = sb.count;
			last_space_chars = line_chars;
			has_space = true;
		}
		sb_append_buf(&sb, (const char *)p, n);
		p += n;
		++line_chars;

		if (line_chars >= max_chars && *p != '\0' && *p != '\n') {
			if (has_space && last_space_chars > max_chars / 2) {
				sb.items[last_space_out] = '\n';
				line_chars = line_chars - last_space_chars - 1;
			} else {
				sb_append_buf(&sb, "\n", 1);
				line_chars = 0;
			}
			has_space = false;
		}
	}
	sb_append_null(&sb);
	const char *out = temp_strdup(sb.items);
	sb_free(sb);
	return out;
}

const char *md_table_header_cls(const MD_Table_Style *st, bool is_child) {
	const char *bg = "cat:bg-gray-200";
	const char *txt = "cat:text-gray-700";
	const char *sz = "text-sm";
	if (is_child) {
		sz = "text-xs";
	}
	if (st != NULL) {
		if (st->header_bg != NULL && st->header_bg[0] != '\0') bg = st->header_bg;
		if (st->header_text != NULL && st->header_text[0] != '\0') txt = st->header_text;
		if (st->header_size != NULL && st->header_size[0] != '\0') sz = st->header_size;
	}
	return temp_sprintf("%s %s %s", bg, txt, sz);
}

const char *md_table_cell_cls(const MD_Table_Style *st, bool is_child) {
	(void)is_child;
	const char *bg = "";
	const char *txt = "cat:text-gray-700";
	const char *sz = "text-sm";
	if (st != NULL) {
		if (st->cell_bg != NULL && st->cell_bg[0] != '\0') bg = st->cell_bg;
		if (st->cell_text != NULL && st->cell_text[0] != '\0') txt = st->cell_text;
		if (st->cell_size != NULL && st->cell_size[0] != '\0') sz = st->cell_size;
	}
	return temp_sprintf("%s %s %s", bg, txt, sz);
}

const char *md_pivot_cell_render(const MD_Column *col, const MD_Row_Pivot *pivot) {
	if (col == NULL || pivot == NULL || pivot->dim_count == 0) {
		return "";
	}
	bool use_table = true;
	if (col->style != NULL && strcmp(col->style, "stack") == 0) {
		use_table = false;
	}
	if (pivot->dim_count > 4) {
		use_table = false;
	}
	String_Builder buf = {0};
	String_Builder *sb = &buf;
#   include "build/h_to_html/component/md_cell_pivot.h"
	sb_append_null(&buf);
	const char *out = temp_strdup(buf.items);
	sb_free(buf);
	return out;
}
