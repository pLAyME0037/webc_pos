#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>

/* ---- Platform gate ------------------------------------------------------
 *
 * Switching stacks is hand written here, so there is nothing portable to fall
 * back on: either this OS/CPU combination is one we carry code for, or the
 * build stops right at this #error instead of producing a context switch
 * that quietly does not switch contexts.
 *
 *   Linux, macOS   x86_64, aarch64    stackful, per-arch assembler (arch_*.h)
 *   Windows         any CPU            Win32 fibers (CreateFiber/SwitchToFiber)
 *
 * Windows is not CPU-checked on purpose: fibers are plain C, so any Windows
 * CPU works and narrowing it would reject builds that are fine. Unix does
 * need hand-written assembler, so only the two architectures that actually
 * have an arch_*.h are accepted.
 */
#if defined(_WIN32)
#  define COROUTINE_WINDOWS 1
#elif defined(__linux__) || defined(__APPLE__) || defined(__unix__)
#  define COROUTINE_UNIX 1
#else
#  error "coroutine: unsupported OS (need Linux, macOS or Windows)"
#endif

#if defined(__x86_64__) || defined(_M_X64)
#  define COROUTINE_ARCH_X86_64 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#  define COROUTINE_ARCH_AARCH64 1
#endif

#if defined(COROUTINE_UNIX) && !defined(COROUTINE_ARCH_X86_64) && !defined(COROUTINE_ARCH_AARCH64)
#  error "coroutine: unsupported CPU architecture on Unix (need x86_64 or aarch64)"
#endif

#if defined(COROUTINE_WINDOWS)
/* winsock2.h has to come before windows.h, which would otherwise drag in the
 * winsock1 declarations and make the two clash. */
#  include <winsock2.h>
#  include <windows.h>
#else
#  include <poll.h>
#  include <unistd.h>
#  include <sys/mman.h>
#endif

#include "coroutine.h"

// TODO: make the stack size customizable by the user
/* 1024 pages of stack per coroutine, whatever the host's page size is.
 * sysconf(_SC_PAGESIZE) rather than getpagesize(): the latter is obsolete in
 * POSIX.1-2008 and not something to lean on when the target list is this
 * wide. */
static size_t coroutine__stack_capacity(void)
{
#if defined(COROUTINE_WINDOWS)
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return (size_t)1024 * (size_t)info.dwPageSize;
#else
    long page = sysconf(_SC_PAGESIZE);
    return (size_t)1024 * (size_t)(page > 0 ? page : 4096);
#endif
}

#if defined(COROUTINE_UNIX)
/* mmap() flags differ across the Unixes we support: MAP_STACK and
 * MAP_GROWSDOWN are Linux-only and macOS has neither. Pick them up when the
 * host defines them, so Linux keeps exactly the flags it had before this
 * file learned about other platforms. */
static void *coroutine__alloc_stack(size_t size)
{
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#  ifdef MAP_STACK
    flags |= MAP_STACK;
#  endif
#  ifdef MAP_GROWSDOWN
    flags |= MAP_GROWSDOWN;
#  endif
    void *base = mmap(NULL, size, PROT_READ | PROT_WRITE, flags, -1, 0);
    return base == MAP_FAILED ? NULL : base;
}
#endif

// Initial capacity of a dynamic array
#ifndef DA_INIT_CAP
#define DA_INIT_CAP 256
#endif

// Append an item to a dynamic array
#define da_append(da, item)                                                          \
    do {                                                                             \
        if ((da)->count >= (da)->capacity) {                                         \
            (da)->capacity = (da)->capacity == 0 ? DA_INIT_CAP : (da)->capacity*2;   \
            (da)->items = realloc((da)->items, (da)->capacity*sizeof(*(da)->items)); \
            assert((da)->items != NULL && "Buy more RAM lol");                       \
        }                                                                            \
                                                                                     \
        (da)->items[(da)->count++] = (item);                                         \
    } while (0)

#define da_remove_unordered(da, i)                   \
    do {                                             \
        size_t j = (i);                              \
        assert(j < (da)->count);                     \
        (da)->items[j] = (da)->items[--(da)->count]; \
    } while(0)

#define UNUSED(x) (void)(x)
#define TODO(message)                                                       \
    do {                                                                    \
        fprintf(stderr, "%s:%d: TODO: %s \n", __FILE__, __LINE__, message); \
        abort();                                                            \
    } while(0)
#define UNREACHABLE(message) \
    do { \
        fprintf(stderr, "%s:%d: UNREACHABLE: %s\n", __FILE__, __LINE__, message); \
        abort(); \
    } while(0)

typedef struct {
#if defined(COROUTINE_WINDOWS)
    /* A fiber owns its stack, so the handle is all there is to track. */
    void *fiber;
#else
    void *rsp;
    void *stack_base;
#endif
} Context;

typedef struct {
    Context *items;
    size_t count;
    size_t capacity;
} Contexts;

typedef struct {
    size_t *items;
    size_t count;
    size_t capacity;
} Indices;

#if defined(COROUTINE_WINDOWS)
typedef WSAPOLLFD Poll_FD;
#else
typedef struct pollfd Poll_FD;
#endif

typedef struct {
    Poll_FD *items;
    size_t    count;
    size_t    capacity;
} Polls;

/* poll() is POSIX; Windows ships the same shape of call as WSAPoll(). */
static int coroutine__poll(Poll_FD *fds, size_t count, int timeout)
{
#if defined(COROUTINE_WINDOWS)
    return WSAPoll(fds, (ULONG)count, timeout);
#else
    return poll(fds, (nfds_t)count, timeout);
#endif
}

// TODO: coroutines library probably does not work well in multithreaded environment
static size_t current    = 0;
static Indices active    = {0};
static Indices dead      = {0};
static Contexts contexts = {0};
static Indices asleep    = {0};
static Polls polls       = {0};

typedef enum {
    SM_NONE = 0,
    SM_READ,
    SM_WRITE,
} Sleep_Mode;

void coroutine_switch_context(void *rsp, Sleep_Mode sm, int fd);

/* ---- The actual stack switch --------------------------------------------
 * Unix keeps hand-written assembler, one header per architecture so that
 * every @arch site for a CPU lives in a single file that can also be
 * assembled on its own. Windows has no assembler at all -- fibers -- so its
 * three entry points are plain C functions that hand coroutine_switch_context()
 * a NULL stack and let SwitchToFiber() do the work. */
#if defined(COROUTINE_WINDOWS)

void coroutine_yield(void) {
    coroutine_switch_context(NULL, SM_NONE, 0);
}

void coroutine_sleep_read(int fd) {
    coroutine_switch_context(NULL, SM_READ, fd);
}

void coroutine_sleep_write(int fd) {
    coroutine_switch_context(NULL, SM_WRITE, fd);
}

#elif defined(COROUTINE_ARCH_X86_64)

#include "arch_x86_64.h"

#elif defined(COROUTINE_ARCH_AARCH64)

#include "arch_aarch64.h"

#endif

/* Hand the CPU to coroutine `id`.
 *
 * On Unix this never returns: the saved stack pointer replaces ours and
 * execution carries on wherever that coroutine suspended. On Windows
 * SwitchToFiber() returns the next time somebody switches back to *this*
 * fiber, which is precisely the "the yield returned" moment its caller has
 * been waiting for -- so the ordinary call/return path completes normally
 * there and falling out of this function is the correct behaviour, not a
 * bug: the return below IS the yield returning. */
static void coroutine__resume(size_t id) {
#if defined(COROUTINE_WINDOWS)
    SwitchToFiber(contexts.items[id].fiber);
#else
    coroutine_restore_context(contexts.items[id].rsp);
#endif
}

void coroutine_switch_context(void *rsp, Sleep_Mode sm, int fd) {
#if defined(COROUTINE_WINDOWS)
    /* The fiber handle never changes, so there is no stack pointer to stash. */
    (void) rsp;
#else
    contexts.items[active.items[current]].rsp = rsp;
#endif

    switch (sm) {
    case SM_NONE: current += 1; break;
    case SM_READ: {
        da_append(&asleep, active.items[current]);
        Poll_FD pfd = {.fd = fd, .events = POLLRDNORM,};
        da_append(&polls, pfd);
        da_remove_unordered(&active, current);
    } break;

    case SM_WRITE: {
        da_append(&asleep, active.items[current]);
        Poll_FD pfd = {.fd = fd, .events = POLLWRNORM,};
        da_append(&polls, pfd);
        da_remove_unordered(&active, current);
    } break;

    default: UNREACHABLE("coroutine_switch_context");
    }

    if (polls.count > 0) {
        int timeout = active.count == 0 ? -1 : 0;
        int result = coroutine__poll(polls.items, polls.count, timeout);
        if (result < 0) TODO("poll");

        for (size_t i = 0; i < polls.count;) {
            if (polls.items[i].revents) {
                size_t id = asleep.items[i];
                da_remove_unordered(&polls, i);
                da_remove_unordered(&asleep, i);
                da_append(&active, id);
            } else {
                ++i;
            }
        }
    }

    assert(active.count > 0);
    current %= active.count;
    coroutine__resume(active.items[current]);
}

#if defined(COROUTINE_WINDOWS)
/* Declared here because the fiber entry point below needs it; defined right
 * after coroutine_init(). It never returns. */
void coroutine__finish_current(void);

typedef struct {
    void (*f)(void *);
    void *arg;
} Coro_Start;

/* CreateFiber's entry point: unwrap the closure coroutine_go() packed up,
 * run it, then retire this coroutine for good. */
static VOID WINAPI coroutine__fiber_start(LPVOID param)
{
    Coro_Start *start = (Coro_Start *)param;
    void (*f)(void *) = start->f;
    void *arg = start->arg;
    free(start);
    f(arg);
    coroutine__finish_current();
}
#endif

// TODO: think how to get rid of coroutine_init() call at all
void coroutine_init(void)
{
    if (contexts.count != 0) return;
#if defined(COROUTINE_WINDOWS)
    /* The main coroutine *is* this thread, and a thread only becomes a fiber
     * by converting itself -- that conversion is what gives us something to
     * SwitchToFiber() back to. */
    if (!IsThreadAFiber() && ConvertThreadToFiber(NULL) == NULL) {
        UNREACHABLE("coroutine_init: ConvertThreadToFiber failed");
    }
    da_append(&contexts, ((Context){ .fiber = GetCurrentFiber() }));
#else
    da_append(&contexts, (Context){0});
#endif
    da_append(&active, 0);
}

void coroutine__finish_current(void)
{
    if (active.items[current] == 0) {
        UNREACHABLE("Main Coroutine with id == 0 should never reach this place");
    }

    da_append(&dead, active.items[current]);
    da_remove_unordered(&active, current);

    if (polls.count > 0) {
        int timeout = active.count == 0 ? -1 : 0;
        int result = coroutine__poll(polls.items, polls.count, timeout);
        if (result < 0) TODO("poll");

        for (size_t i = 0; i < polls.count;) {
            if (polls.items[i].revents) {
                size_t id = asleep.items[i];
                da_remove_unordered(&polls, i);
                da_remove_unordered(&asleep, i);
                da_append(&active, id);
            } else {
                ++i;
            }
        }
    }

    assert(active.count > 0);
    current %= active.count;
    coroutine__resume(active.items[current]);
}

void coroutine_go(void (*f)(void*), void *arg)
{
    size_t id;
    if (dead.count > 0) {
        id = dead.items[--dead.count];
#if defined(COROUTINE_WINDOWS)
        /* That fiber was left suspended for good; its handle still owns a
         * whole stack, so release it before reusing the slot. */
        DeleteFiber(contexts.items[id].fiber);
        contexts.items[id].fiber = NULL;
#endif
    } else {
        da_append(&contexts, ((Context){0}));
        id = contexts.count-1;
#if defined(COROUTINE_WINDOWS)
        contexts.items[id].fiber = NULL;
#else
        contexts.items[id].stack_base = coroutine__alloc_stack(coroutine__stack_capacity());
        assert(contexts.items[id].stack_base != NULL);
#endif
    }

#if defined(COROUTINE_WINDOWS)
    /* CreateFiber runs the entry point as soon as somebody switches to it,
     * which is exactly when coroutine__fiber_start() wants the closure. */
    Coro_Start *start = malloc(sizeof(*start));
    assert(start != NULL);
    start->f = f;
    start->arg = arg;
    contexts.items[id].fiber = CreateFiber((DWORD)coroutine__stack_capacity(),
                                           coroutine__fiber_start, start);
    assert(contexts.items[id].fiber != NULL);
#else
    void **rsp = (void**)((char*)contexts.items[id].stack_base + coroutine__stack_capacity());
    // @arch the frame layout has to match the restore order in arch_*.h
#if defined(COROUTINE_ARCH_X86_64)
    *(--rsp) = coroutine__finish_current;
    *(--rsp) = f;
    *(--rsp) = arg; // push rdi
    *(--rsp) = 0;   // push rbx
    *(--rsp) = 0;   // push rbp
    *(--rsp) = 0;   // push r12
    *(--rsp) = 0;   // push r13
    *(--rsp) = 0;   // push r14
    *(--rsp) = 0;   // push r15
    *(--rsp) = 0;   // 8-byte pad (see arch_x86_64.h)
#elif defined(COROUTINE_ARCH_AARCH64)
    /* 20 slots: d8..d15 (zeroed) followed by x19..x30, with x19 = f,
     * x20 = arg and x30 = coroutine__start. arch_aarch64.h pops them in
     * that order and the trampoline turns them into a call to f(arg). */
    rsp -= 20;
    memset(rsp, 0, 20*sizeof(*rsp));
    rsp[8]  = f;                /* x19 */
    rsp[9]  = arg;              /* x20 */
    rsp[19] = coroutine__start; /* x30 */
#endif
    contexts.items[id].rsp = rsp;
#endif

    da_append(&active, id);
}

size_t coroutine_id(void) {
    return active.items[current];
}

size_t coroutine_alive(void) {
    return active.count;
}

void coroutine_wake_up(size_t id) {
    // @speed coroutine_wake_up is linear
    for (size_t i = 0; i < asleep.count; ++i) {
        if (asleep.items[i] == id) {
            da_remove_unordered(&asleep, id);
            da_remove_unordered(&polls, id);
            da_append(&active, id);
            return;
        }
    }
}
