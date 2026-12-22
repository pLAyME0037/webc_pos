#ifndef WEBC_CORE_DEBUG_H_
#define WEBC_CORE_DEBUG_H_

/* Whole-system debug sessions shared by `webc` and `tt`.
 *
 * The parser is header-only so src/tt.c (built as a standalone compiler
 * without the webc object files) and the main webc binary speak the exact
 * same CLI/env contract. The webc binary owns the one global session in
 * src/core/debug.c and exposes it to every translation unit.
 *
 * Forms accepted by both programs:
 *   --debug                 enable every topic (same as --debug=all)
 *   --debug=session,http    enable only the listed topics
 *   --debug-session[=...]   long alias of --debug
 *   -d[=...]                short alias
 *   --no-debug              disable
 * Environment: WEBC_DEBUG (and WEBC_DEBUG_SESSION) for webc, plus TT_DEBUG
 * (and TT_DEBUG_SESSION) / WEBC_DEBUG for tt. Value 1/on/true/yes/all enables
 * all; a comma-separated topic list enables those topics; 0/off/false/no
 * disables. An empty value means all.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum {
    WEBC_DEBUG_TOPIC_SESSION  = 1u << 0, /* lifecycle/config summaries */
    WEBC_DEBUG_TOPIC_HTTP     = 1u << 1, /* request/response lines */
    WEBC_DEBUG_TOPIC_SQL      = 1u << 2, /* prepared statements/migrations */
    WEBC_DEBUG_TOPIC_TR       = 1u << 3, /* i18n resolution/misses */
    WEBC_DEBUG_TOPIC_TEMPLATE = 1u << 4, /* tt chunks + source mapping */
    WEBC_DEBUG_TOPIC_BUILD    = 1u << 5, /* dev/build coordination */
};

#define WEBC_DEBUG_TOPIC_ALL ((1u << 6) - 1u)

typedef struct {
    bool     enabled;
    unsigned topics;
    char     spec[160]; /* canonical-ish last CLI/env spec, for child env */
} Debug_Session;

static inline bool debug_ci_eq_n(const char *s, size_t len, const char *lit) {
    size_t i = 0;
    for (; i < len && lit[i]; ++i) {
        char a = s[i];
        char b = lit[i];
        if (a >= 'A' && a <= 'Z') a = (char) (a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char) (b - 'A' + 'a');
        if (a != b) return false;
    }
    return i == len && lit[i] == '\0';
}

static inline void debug_session_clear(Debug_Session *ds) {
    ds->enabled = false;
    ds->topics = 0;
    ds->spec[0] = '\0';
}

static inline void debug_session_copy_spec(Debug_Session *ds, const char *spec) {
    size_t n = spec ? strlen(spec) : 0;
    if (n >= sizeof(ds->spec)) n = sizeof(ds->spec) - 1;
    if (n) memcpy(ds->spec, spec, n);
    ds->spec[n] = '\0';
}

static inline bool debug_session_has(const Debug_Session *ds,
                                     unsigned             topic_mask) {
    return ds && ds->enabled && (ds->topics & topic_mask) != 0;
}

static inline unsigned debug_topic_mask(const char *s, size_t len) {
    if (debug_ci_eq_n(s, len, "all") || debug_ci_eq_n(s, len, "1")
        || debug_ci_eq_n(s, len, "on") || debug_ci_eq_n(s, len, "true")
        || debug_ci_eq_n(s, len, "yes")) return WEBC_DEBUG_TOPIC_ALL;
    if (debug_ci_eq_n(s, len, "session") || debug_ci_eq_n(s, len, "lifecycle")
        || debug_ci_eq_n(s, len, "config")) return WEBC_DEBUG_TOPIC_SESSION;
    if (debug_ci_eq_n(s, len, "http") || debug_ci_eq_n(s, len, "request")
        || debug_ci_eq_n(s, len, "route") || debug_ci_eq_n(s, len, "routes"))
        return WEBC_DEBUG_TOPIC_HTTP;
    if (debug_ci_eq_n(s, len, "sql") || debug_ci_eq_n(s, len, "db")
        || debug_ci_eq_n(s, len, "query")) return WEBC_DEBUG_TOPIC_SQL;
    if (debug_ci_eq_n(s, len, "tr") || debug_ci_eq_n(s, len, "i18n")
        || debug_ci_eq_n(s, len, "lang")) return WEBC_DEBUG_TOPIC_TR;
    if (debug_ci_eq_n(s, len, "template") || debug_ci_eq_n(s, len, "tt")
        || debug_ci_eq_n(s, len, "templates")) return WEBC_DEBUG_TOPIC_TEMPLATE;
    if (debug_ci_eq_n(s, len, "build") || debug_ci_eq_n(s, len, "watch")
        || debug_ci_eq_n(s, len, "dev") || debug_ci_eq_n(s, len, "nob"))
        return WEBC_DEBUG_TOPIC_BUILD;
    return 0;
}

static inline bool debug_spec_is_off(const char *s, size_t len) {
    return debug_ci_eq_n(s, len, "0") || debug_ci_eq_n(s, len, "off")
        || debug_ci_eq_n(s, len, "false") || debug_ci_eq_n(s, len, "no")
        || debug_ci_eq_n(s, len, "none");
}

/* Parse a value (`all`, `1`, or comma/space-separated topic names). Returns
 * true when the spec was understood (unknown names are ignored; if none are
 * recognized the session is left untouched except for the off controls). */
static inline bool debug_session_parse_spec(Debug_Session *ds,
                                            const char       *spec,
                                            bool              enable) {
    if (!enable) {
        debug_session_clear(ds);
        return true;
    }
    if (!spec || spec[0] == '\0') {
        ds->enabled = true;
        ds->topics = WEBC_DEBUG_TOPIC_ALL;
        debug_session_copy_spec(ds, "all");
        return true;
    }
    size_t n = strlen(spec);
    if (debug_spec_is_off(spec, n)) {
        debug_session_clear(ds);
        return true;
    }
    unsigned topics = 0;
    const char *p = spec;
    while (*p) {
        while (*p == ',' || *p == ' ' || *p == '\t' || *p == '+') ++p;
        const char *start = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t' && *p != '+') ++p;
        if (p > start) topics |= debug_topic_mask(start, (size_t) (p - start));
    }
    if (topics != 0) {
        ds->enabled = true;
        ds->topics = topics;
        debug_session_copy_spec(ds, spec);
        return true;
    }
    return false;
}

/* Consume one argv entry if it is a debug switch. Leaves argv untouched for
 * every other argument. */
static inline bool debug_session_parse_arg(Debug_Session *ds, const char *arg) {
    if (!arg) return false;
    const char *spec = NULL;
    if (strcmp(arg, "--debug") == 0 || strcmp(arg, "-d") == 0
        || strcmp(arg, "--debug-session") == 0) {
        return debug_session_parse_spec(ds, NULL, true);
    }
    if (strcmp(arg, "--no-debug") == 0 || strcmp(arg, "--no-debug-session") == 0) {
        return debug_session_parse_spec(ds, NULL, false);
    }
    if (strncmp(arg, "--debug=", 8) == 0) spec = arg + 8;
    else if (strncmp(arg, "--debug-session=", 16) == 0) spec = arg + 16;
    else if (strncmp(arg, "-d=", 3) == 0) spec = arg + 3;
    else if (strncmp(arg, "-d", 2) == 0 && arg[2] != '\0') spec = arg + 2;
    else return false;
    if (!debug_session_parse_spec(ds, spec, true)) {
        /* Unknown topic spellings still mean "debug requested": fall back to
         * all so a typo never makes a diagnostic session go silent. */
        return debug_session_parse_spec(ds, "all", true);
    }
    return true;
}

/* Read the first present env variable from `names`. Returns false when none
 * is set; a present empty value enables all topics. */
static inline bool debug_session_parse_env(Debug_Session  *ds,
                                           const char *const *names,
                                           size_t              count) {
    for (size_t i = 0; i < count; ++i) {
        const char *v = getenv(names[i]);
        if (!v) continue;
        if (!debug_session_parse_spec(ds, v[0] ? v : "all", true)) {
            debug_session_parse_spec(ds, "all", true);
        }
        return true;
    }
    return false;
}

/* webc binary side (implemented in src/core/debug.c). tt only uses the
 * header-only parser above and never references these symbols. */
extern Debug_Session webc_debug_session;

void        webc_debug_init_env(void);
void        webc_debug_export_env(void);
bool        webc_debug_enabled(unsigned topic_mask);
const char *webc_debug_spec(void);
void        webc_debug_log(const char *fmt, ...);

#endif /* WEBC_CORE_DEBUG_H_ */
