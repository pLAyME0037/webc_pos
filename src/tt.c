#include <stdio.h>
#include <assert.h>
#include <stdint.h>
#define NOB_IMPLEMENTATION
#define NOB_STRIP_PREFIX
#include "../third_party/nob/nob.h"

void compile_c_code(String_View s) {
    printf("%.*s\n", (int) s.count, s.data);
}

void compile_byte_array(String_View s) {
    printf("OUT(\"");
    for (uint64_t i = 0; i < s.count; ++i) {
        printf("\\x%02x", s.data[i]);
    }
    // %llu + the cast, not %lu: size_t is 32-bit `long` on some Windows
    // toolchains and 64-bit `long` on Linux, so the bare %lu miscompiles
    // the generated literal on one side or the other.
    printf("\", %llu);\n", (unsigned long long) s.count);
}

#define OPEN_C_TAG "<c>"
#define CLOSE_C_TAG "</c>"

int main(int argc, char *argv[]) {
    if (argc < 2) {
        fprintf(stderr, "Usage: ./tt <tmplat.h.tt>\n");
        return 1;
    }
    String_Builder sb = {0};
    const char *filepath = argv[1];
    if (!nob_read_entire_file(filepath, &sb)) return 1;
    String_View tmplat = sb_to_sv(sb);
    // Auto-gate: every generated header opens the emit macros (OUT/STR/...)
    // before its body and closes them after - hosts just #include it, no
    // hand-rolled #define/#undef fences. Ownership marks in tpl_emit.h make
    // this nesting-safe for templates included from other templates.
    printf("#include \"src/core/tpl_emit.h\"\n");
    int c_code_mode = 0;
    while (tmplat.count) {
        String_View tag;
        if (c_code_mode) { tag = sv_from_cstr(CLOSE_C_TAG); }
        else { tag = sv_from_cstr(OPEN_C_TAG); }
        String_View token = sv_chop_by_sv(&tmplat, &tag);
        if (c_code_mode) compile_c_code(token);
        else compile_byte_array(token);
        c_code_mode = !c_code_mode;
    }
    printf("#include \"src/core/tpl_ungate.h\"\n");
    return 0;
}
