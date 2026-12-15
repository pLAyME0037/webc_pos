/* x86_64 context switch for the coroutine library (System V ABI, Unix).
 *
 * Every function here has to stay `naked`: the whole point is that the
 * compiler emits no prologue, because the stack pointer we hand to
 * coroutine_switch_context() must be the caller's, exactly as it looked when
 * the function was entered.
 *
 * Register save order on the way down (each push goes to a lower address):
 *
 *     rdi, rbp, rbx, r12, r13, r14, r15, pad
 *
 * so coroutine_restore_context() walks them back in reverse: pad, r15 .. r12,
 * rbx, rbp, rdi, then `ret` pops the return address. rdi is not callee-saved;
 * it is a slot that happens to be popped back into rdi, which is how a new
 * coroutine receives its argument. `pad` is not a register at all: it is
 * 8 bytes subtracted after the pushes.
 *
 * Why the pad exists: a function entered via `call` sees rsp ~= 8 (mod 16),
 * and gcc builds its frames assuming exactly that. Seven pushes leave rsp
 * ~= 0, so coroutine_switch_context() would subtract from the wrong base and
 * call poll()/realloc() with a misaligned stack -- which is invisible until a
 * compiler decides to use an aligned SSE spill. Eight slots restores the
 * alignment a real `call` would have provided. coroutine_go() mirrors the
 * same layout for a fresh stack (see COROUTINE_ARCH_X86_64 there).
 *
 * No include guard: this is a textual include, used exactly once.
 */

void __attribute__((naked)) coroutine_yield(void)
{
    // @arch
    asm(
    "    pushq %rdi\n"
    "    pushq %rbp\n"
    "    pushq %rbx\n"
    "    pushq %r12\n"
    "    pushq %r13\n"
    "    pushq %r14\n"
    "    pushq %r15\n"
    "    subq $8, %rsp\n"      // pad -> 8 slots, rsp ~= 8 (mod 16)
    "    movq %rsp, %rdi\n"     // rsp
    "    movq $0, %rsi\n"       // sm = SM_NONE
    "    jmp coroutine_switch_context\n");
}

void __attribute__((naked)) coroutine_sleep_read(int fd __attribute__((unused)))
{
    // @arch
    asm(
    "    pushq %rdi\n"
    "    pushq %rbp\n"
    "    pushq %rbx\n"
    "    pushq %r12\n"
    "    pushq %r13\n"
    "    pushq %r14\n"
    "    pushq %r15\n"
    "    subq $8, %rsp\n"      // pad -> 8 slots, rsp ~= 8 (mod 16)
    "    movq %rdi, %rdx\n"     // fd
    "    movq %rsp, %rdi\n"     // rsp
    "    movq $1, %rsi\n"       // sm = SM_READ
    "    jmp coroutine_switch_context\n");
}

void __attribute__((naked)) coroutine_sleep_write(int fd __attribute__((unused)))
{
    // @arch
    asm(
    "    pushq %rdi\n"
    "    pushq %rbp\n"
    "    pushq %rbx\n"
    "    pushq %r12\n"
    "    pushq %r13\n"
    "    pushq %r14\n"
    "    pushq %r15\n"
    "    subq $8, %rsp\n"      // pad -> 8 slots, rsp ~= 8 (mod 16)
    "    movq %rdi, %rdx\n"     // fd
    "    movq %rsp, %rdi\n"     // rsp
    "    movq $2, %rsi\n"       // sm = SM_WRITE
    "    jmp coroutine_switch_context\n");
}

void __attribute__((naked)) coroutine_restore_context(void *rsp __attribute__((unused)))
{
    // @arch
    asm(
    "    movq %rdi, %rsp\n"
    "    addq $8, %rsp\n"      // skip the pad pushed by coroutine_yield()
    "    popq %r15\n"
    "    popq %r14\n"
    "    popq %r13\n"
    "    popq %r12\n"
    "    popq %rbx\n"
    "    popq %rbp\n"
    "    popq %rdi\n"
    "    ret\n");
}
