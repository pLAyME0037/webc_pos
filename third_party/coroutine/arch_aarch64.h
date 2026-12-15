/* aarch64 context switch for the coroutine library (AAPCS64, Unix).
 *
 * Written as top-level assembler on purpose. GCC does not implement
 * __attribute__((naked)) on AArch64 -- see gcc PR77882, still open -- so a
 * "naked" C function would quietly come back with a prologue and the stack
 * pointer handed to coroutine_switch_context() would be off by whatever that
 * prologue subtracted. clang does accept naked here, but the same source has
 * to build with both compilers, and a silently wrong context switch is
 * exactly what this file exists to avoid.
 *
 * Saved frame, from the top of the stack downwards (160 bytes, so the stack
 * pointer stays 16-byte aligned, which AAPCS64 requires at every function
 * entry and every call):
 *
 *     x29, x30 | x27, x28 | x25, x26 | x23, x24 | x21, x22 | x19, x20
 *     | d14, d15 | d12, d13 | d10, d11 | d8, d9
 *
 * coroutine_restore_context() walks that back in the opposite order and then
 * `ret`s through the restored x30, which is where the suspended coroutine was
 * about to return to. coroutine_go() builds the identical layout for a fresh
 * stack (see COROUTINE_ARCH_AARCH64 in coroutine.c), with x19 = f, x20 = arg
 * and x30 = coroutine__start: the trampoline loads the argument, calls f, and
 * falls into coroutine__finish_current(). x86_64 does not need a trampoline
 * because its `ret` pops the return address off the stack instead of reading
 * a register, but aarch64 has no such slot to smuggle the argument through.
 *
 * No include guard: this is a textual include, used exactly once.
 */

#ifdef __APPLE__
/* Mach-O decorates C symbols with a leading underscore. */
#  define COROUTINE_SYM(name) "_" name
#  define COROUTINE_FUNC_TYPE(name)
#else
#  define COROUTINE_SYM(name) name
#  define COROUTINE_FUNC_TYPE(name) ".type " name ", %function\n"
#endif

/* Called from coroutine.c; defined by the assembler below. */
void coroutine_restore_context(void *rsp);
void coroutine__start(void);

__asm__(
".text\n"
".p2align 2\n"

/* void coroutine_yield(void) -- Sleep_Mode SM_NONE. */
".globl " COROUTINE_SYM("coroutine_yield") "\n"
COROUTINE_FUNC_TYPE("coroutine_yield")
COROUTINE_SYM("coroutine_yield") ":\n"
"    stp x29, x30, [sp, #-16]!\n"
"    stp x27, x28, [sp, #-16]!\n"
"    stp x25, x26, [sp, #-16]!\n"
"    stp x23, x24, [sp, #-16]!\n"
"    stp x21, x22, [sp, #-16]!\n"
"    stp x19, x20, [sp, #-16]!\n"
"    stp d14, d15, [sp, #-16]!\n"
"    stp d12, d13, [sp, #-16]!\n"
"    stp d10, d11, [sp, #-16]!\n"
"    stp d8,  d9,  [sp, #-16]!\n"
"    mov x0, sp\n"
"    mov x1, #0\n"            /* sm = SM_NONE */
"    mov x2, #0\n"            /* fd unused */
"    b coroutine_switch_context\n"

/* void coroutine_sleep_read(int fd) -- Sleep_Mode SM_READ. */
".globl " COROUTINE_SYM("coroutine_sleep_read") "\n"
COROUTINE_FUNC_TYPE("coroutine_sleep_read")
COROUTINE_SYM("coroutine_sleep_read") ":\n"
"    stp x29, x30, [sp, #-16]!\n"
"    stp x27, x28, [sp, #-16]!\n"
"    stp x25, x26, [sp, #-16]!\n"
"    stp x23, x24, [sp, #-16]!\n"
"    stp x21, x22, [sp, #-16]!\n"
"    stp x19, x20, [sp, #-16]!\n"
"    stp d14, d15, [sp, #-16]!\n"
"    stp d12, d13, [sp, #-16]!\n"
"    stp d10, d11, [sp, #-16]!\n"
"    stp d8,  d9,  [sp, #-16]!\n"
"    mov x2, x0\n"            /* fd */
"    mov x0, sp\n"            /* rsp */
"    mov x1, #1\n"            /* sm = SM_READ */
"    b coroutine_switch_context\n"

/* void coroutine_sleep_write(int fd) -- Sleep_Mode SM_WRITE. */
".globl " COROUTINE_SYM("coroutine_sleep_write") "\n"
COROUTINE_FUNC_TYPE("coroutine_sleep_write")
COROUTINE_SYM("coroutine_sleep_write") ":\n"
"    stp x29, x30, [sp, #-16]!\n"
"    stp x27, x28, [sp, #-16]!\n"
"    stp x25, x26, [sp, #-16]!\n"
"    stp x23, x24, [sp, #-16]!\n"
"    stp x21, x22, [sp, #-16]!\n"
"    stp x19, x20, [sp, #-16]!\n"
"    stp d14, d15, [sp, #-16]!\n"
"    stp d12, d13, [sp, #-16]!\n"
"    stp d10, d11, [sp, #-16]!\n"
"    stp d8,  d9,  [sp, #-16]!\n"
"    mov x2, x0\n"            /* fd */
"    mov x0, sp\n"            /* rsp */
"    mov x1, #2\n"            /* sm = SM_WRITE */
"    b coroutine_switch_context\n"

/* void coroutine_restore_context(void *rsp) */
".globl " COROUTINE_SYM("coroutine_restore_context") "\n"
COROUTINE_FUNC_TYPE("coroutine_restore_context")
COROUTINE_SYM("coroutine_restore_context") ":\n"
"    mov sp, x0\n"
"    ldp d8,  d9,  [sp], #16\n"
"    ldp d10, d11, [sp], #16\n"
"    ldp d12, d13, [sp], #16\n"
"    ldp d14, d15, [sp], #16\n"
"    ldp x19, x20, [sp], #16\n"
"    ldp x21, x22, [sp], #16\n"
"    ldp x23, x24, [sp], #16\n"
"    ldp x25, x26, [sp], #16\n"
"    ldp x27, x28, [sp], #16\n"
"    ldp x29, x30, [sp], #16\n"
"    ret\n"

/* Entry point of a brand new coroutine, reached by the `ret` above.
 * x19 = f, x20 = arg, both restored from the frame coroutine_go() built. */
".globl " COROUTINE_SYM("coroutine__start") "\n"
COROUTINE_FUNC_TYPE("coroutine__start")
COROUTINE_SYM("coroutine__start") ":\n"
"    mov x0, x20\n"
"    blr x19\n"               /* f(arg); returns to the next instruction */
"    b coroutine__finish_current\n"
);

#undef COROUTINE_SYM
#undef COROUTINE_FUNC_TYPE
