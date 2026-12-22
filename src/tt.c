#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#define NOB_IMPLEMENTATION
#define NOB_STRIP_PREFIX
#include "../third_party/nob/nob.h"
#include "core/debug.h"

/*
 * tt turns an HTML+C template (.h.tt) into a C header that is #included
 * inside a host function. Besides emitting the byte arrays and verbatim C
 * islands, it emits #line directives and column padding around every C
 * island so cc/clang diagnostics point at the original .h.tt position
 * instead of at a generated header line.
 */

typedef struct {
    FILE       *out;
    const char *source_path;
    const char *generated_path;
    uint64_t    out_line;     // physical line number of the next output line
    uint64_t    html_chunks;
    uint64_t    c_chunks;
} Emitter;

static void print_usage(FILE *out) {
    fprintf(out,
        "Usage: ./tt [options] <tmplat.h.tt>\n"
        "\n"
        "Options:\n"
        "  --debug[=topic,...]   Trace template compilation to stderr\n"
        "                        (topics: all, template, tt, build, session;\n"
        "                         also -d[=topic,...], --debug-session[=...])\n"
        "  --no-debug            Disable a debug session from the environment\n"
        "  --help, -h            Show this help\n"
        "\n"
        "Environment: TT_DEBUG=1 (or a topic list) enables the same session;\n"
        "TT_DEBUG_SESSION, WEBC_DEBUG and WEBC_DEBUG_SESSION are also read.\n");
}

static void print_c_string(FILE *out, const char *s) {
    for (const unsigned char *p = (const unsigned char *) (s ? s : ""); *p; ++p) {
        if (*p == '\\' || *p == '"') fputc('\\', out);
        fputc(*p, out);
    }
}

static bool ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s);
    size_t m = strlen(suffix);
    return n >= m && memcmp(s + n - m, suffix, m) == 0;
}

/* Same mapping nob.c uses: display/<path>/X.h.tt -> build/h_to_html/<path>/X.h.
 * Any other input gets a harmless synthetic generated name for the reset
 * #line after C islands. */
static void generated_name_for(const char *input, char *buf, size_t cap) {
    const char *p = input;
    if (strncmp(p, "./", 2) == 0) p += 2;
    if (strncmp(p, "display/", 8) == 0 && ends_with(p, ".h.tt")) {
        size_t rel_len = strlen(p + 8) - 3; // drop trailing ".tt"
        snprintf(buf, cap, "build/h_to_html/%.*s", (int) rel_len, p + 8);
    } else {
        snprintf(buf, cap, "%s.h", p);
    }
}

static void advance_position(const char *data, size_t len,
                             uint64_t *line, uint64_t *col) {
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '\n') {
            (*line) += 1;
            *col = 1;
        } else {
            (*col) += 1;
        }
    }
}

/* Find the next delimiter in data[start..len). Returns its absolute offset. */
static bool find_tag(const char *data, size_t start, size_t len,
                     const char *tag, size_t *found_at) {
    size_t tlen = strlen(tag);
    if (len < tlen || start > len - tlen) return false;
    for (size_t i = start; i + tlen <= len; ++i) {
        if (data[i] == tag[0] && memcmp(data + i, tag, tlen) == 0) {
            *found_at = i;
            return true;
        }
    }
    return false;
}

static void compile_byte_array(Emitter *em, String_View s) {
    fputs("OUT(\"", em->out);
    for (uint64_t i = 0; i < s.count; ++i) {
        // Unsigned cast: plain `char` is signed on x86 and would print
        // 0xffffffe2 instead of 0xe2 for UTF-8 bytes >= 0x80.
        fprintf(em->out, "\\x%02x", (unsigned char) s.data[i]);
    }
    // %llu + the cast, not %lu: size_t is 32-bit `long` on some Windows
    // toolchains and 64-bit `long` on Linux, so the bare %lu miscompiles
    // the generated literal on one side or the other.
    fprintf(em->out, "\", %llu);\n", (unsigned long long) s.count);
    em->out_line += 1;
    em->html_chunks += 1;
}

static void compile_c_code(Emitter *em, String_View s,
                           uint64_t src_line, uint64_t src_col,
                           const Debug_Session *debug) {
    if (debug_session_has(debug, WEBC_DEBUG_TOPIC_TEMPLATE)) {
        fprintf(stderr,
                "tt: debug: %s:%llu:%llu C island (%llu bytes) -> generated line %llu\n",
                em->source_path,
                (unsigned long long) src_line,
                (unsigned long long) src_col,
                (unsigned long long) s.count,
                (unsigned long long) em->out_line);
        fflush(stderr);
    }

    // Compiler diagnostics use byte columns (verified on GCC/Clang), so
    // padding with src_col-1 spaces aligns the first island byte exactly.
    fprintf(em->out, "#line %llu \"", (unsigned long long) src_line);
    print_c_string(em->out, em->source_path);
    fputs("\"\n", em->out);
    em->out_line += 1;

    for (uint64_t i = 1; i < src_col; ++i) fputc(' ', em->out);
    if (s.count > 0) fwrite(s.data, 1, s.count, em->out);
    fputc('\n', em->out);

    uint64_t newlines = 0;
    for (uint64_t i = 0; i < s.count; ++i) {
        if (s.data[i] == '\n') newlines += 1;
    }
    em->out_line += newlines + 1;
    em->c_chunks += 1;

    // Put generated HTML lines back under the generated header's own name
    // so an error in an OUT/STR macro never masquerades as template source.
    // The directive itself sits on physical line em->out_line, so it must
    // assign em->out_line + 1 to the line that follows it.
    fprintf(em->out, "#line %llu \"",
            (unsigned long long) (em->out_line + 1));
    print_c_string(em->out, em->generated_path);
    fputs("\"\n", em->out);
    em->out_line += 1;
}

#define OPEN_C_TAG "<c>"
#define CLOSE_C_TAG "</c>"

int main(int argc, char *argv[]) {
    Debug_Session debug;
    debug_session_clear(&debug);
    static const char *const env_names[] = {
        "TT_DEBUG",
        "TT_DEBUG_SESSION",
        "WEBC_DEBUG",
        "WEBC_DEBUG_SESSION",
    };
    (void) debug_session_parse_env(&debug, env_names,
                                   sizeof(env_names) / sizeof(env_names[0]));

    const char *filepath = NULL;
    bool end_options = false;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!end_options && strcmp(arg, "--") == 0) {
            end_options = true;
            continue;
        }
        if (!end_options && debug_session_parse_arg(&debug, arg)) continue;
        if (!end_options
            && (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0)) {
            print_usage(stdout);
            return 0;
        }
        if (!end_options && arg[0] == '-' && arg[1] != '\0') {
            fprintf(stderr, "tt: unknown option `%s`\n", arg);
            print_usage(stderr);
            return 1;
        }
        if (filepath) {
            fprintf(stderr, "tt: unexpected extra argument `%s`\n", arg);
            print_usage(stderr);
            return 1;
        }
        filepath = arg;
    }
    if (!filepath) {
        print_usage(stderr);
        return 1;
    }

    String_Builder sb = {0};
    if (!nob_read_entire_file(filepath, &sb)) return 1;

    char generated[1024];
    generated_name_for(filepath, generated, sizeof(generated));

    if (debug_session_has(&debug,
            WEBC_DEBUG_TOPIC_TEMPLATE | WEBC_DEBUG_TOPIC_BUILD
            | WEBC_DEBUG_TOPIC_SESSION)) {
        fprintf(stderr,
                "tt: debug: session input=%s generated=%s topics=%s bytes=%zu\n",
                filepath, generated,
                debug.spec[0] ? debug.spec : "all", (size_t) sb.count);
        fflush(stderr);
    }

    Emitter em = {
        .out = stdout,
        .source_path = filepath,
        .generated_path = generated,
        .out_line = 1,
    };
    String_View tmplat = sb_to_sv(sb);

    // Auto-gate: every generated header opens the emit macros (OUT/STR/...)
    // before its body and closes them after - hosts just #include it, no
    // hand-rolled #define/#undef fences. Ownership marks in tpl_emit.h make
    // this nesting-safe for templates included from other templates.
    fputs("#include \"src/core/tpl_emit.h\"\n", em.out);
    em.out_line += 1;

    int c_code_mode = 0;
    size_t offset = 0;
    uint64_t line = 1;
    uint64_t col = 1;
    while (offset < tmplat.count) {
        String_View tag = sv_from_cstr(c_code_mode ? CLOSE_C_TAG : OPEN_C_TAG);
        size_t tag_at = 0;
        bool has_tag = find_tag(tmplat.data, offset, tmplat.count,
                                tag.data, &tag_at);
        size_t token_end = has_tag ? tag_at : tmplat.count;

        String_View token = {
            .data = tmplat.data + offset,
            .count = token_end - offset,
        };
        uint64_t token_line = line;
        uint64_t token_col = col;

        if (c_code_mode) {
            compile_c_code(&em, token, token_line, token_col, &debug);
        } else {
            if (debug_session_has(&debug, WEBC_DEBUG_TOPIC_TEMPLATE)) {
                fprintf(stderr,
                        "tt: debug: %s:%llu:%llu HTML (%llu bytes) -> OUT line %llu\n",
                        filepath,
                        (unsigned long long) token_line,
                        (unsigned long long) token_col,
                        (unsigned long long) token.count,
                        (unsigned long long) em.out_line);
                fflush(stderr);
            }
            compile_byte_array(&em, token);
        }

        advance_position(tmplat.data + offset, token_end - offset, &line, &col);
        offset = token_end;
        if (!has_tag) break;
        advance_position(tmplat.data + offset, tag.count, &line, &col);
        offset += tag.count;
        c_code_mode = !c_code_mode;
    }

    fputs("#include \"src/core/tpl_ungate.h\"\n", em.out);
    em.out_line += 1;

    if (debug_session_has(&debug, WEBC_DEBUG_TOPIC_TEMPLATE
                                | WEBC_DEBUG_TOPIC_BUILD)) {
        fprintf(stderr,
                "tt: debug: done %s (%llu html chunks, %llu C islands, %llu output lines)\n",
                filepath,
                (unsigned long long) em.html_chunks,
                (unsigned long long) em.c_chunks,
                (unsigned long long) em.out_line - 1);
        fflush(stderr);
    }
    sb_free(sb);
    return 0;
}
