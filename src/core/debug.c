#include "src/core/debug.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

Debug_Session webc_debug_session = {0};

void webc_debug_init_env(void) {
    debug_session_clear(&webc_debug_session);
    static const char *const names[] = {
        "WEBC_DEBUG",
        "WEBC_DEBUG_SESSION",
    };
    (void) debug_session_parse_env(&webc_debug_session, names,
                                   sizeof(names) / sizeof(names[0]));
}

const char *webc_debug_spec(void) {
    return webc_debug_session.spec[0] ? webc_debug_session.spec : "all";
}

bool webc_debug_enabled(unsigned topic_mask) {
    return debug_session_has(&webc_debug_session, topic_mask);
}

void webc_debug_export_env(void) {
    const char *spec = webc_debug_session.enabled ? webc_debug_spec() : NULL;
    // Clear every alias too: a parent WEBC_DEBUG_SESSION=1 would otherwise
    // re-enable a child that was started with --no-debug.
    static const char *const names[] = {
        "WEBC_DEBUG",
        "WEBC_DEBUG_SESSION",
        "TT_DEBUG",
        "TT_DEBUG_SESSION",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
#ifdef _WIN32
        _putenv_s(names[i], spec ? spec : "");
#else
        if (spec) setenv(names[i], spec, 1);
        else unsetenv(names[i]);
#endif
    }
}

void webc_debug_log(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fputs("DEBUG webc: ", stderr);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
    fflush(stderr);
    va_end(args);
}
