#include "process_thread_internal.h"
#include "pe_bytes.h"
#include "win86_adapter.h"

#include <string.h>

typedef enum { CREATE, RESUME, EXIT_CODE, EXIT_THREAD, EXIT_PROCESS, CURRENT, SLEEP, CLOSE, THREAD_OPS } ThreadOp;
static const struct { const char *name; unsigned words; } exports[THREAD_OPS] = {
    [CREATE] = {"CreateThread", 6}, [RESUME] = {"ResumeThread", 1},
    [EXIT_CODE] = {"GetExitCodeThread", 2}, [EXIT_THREAD] = {"ExitThread", 1},
    [EXIT_PROCESS] = {"ExitProcess", 1}, [CURRENT] = {"GetCurrentThread", 0},
    [SLEEP] = {"Sleep", 1}, [CLOSE] = {"CloseHandle", 1}
};

typedef struct {
    R86ThreadBridge *bridge;
    uint32_t a[6];
    uint32_t *value;
} ThreadCall;

static ThreadOp thread_op(const char *name)
{
    for (ThreadOp op = CREATE; op < THREAD_OPS; ++op)
        if (!strcmp(name, exports[op].name)) return op;
    return THREAD_OPS;
}

bool r86_thread_supported(const char *name)
{
    return thread_op(name) < CLOSE;
}

static uint8_t *span(const ThreadCall *c, uint32_t va, size_t size, bool writing)
{
    uint8_t *p = r86_process_span(c->bridge->platform->process, va, size, writing);
    if (!p) *c->value = va;
    return p;
}

static int failed(const ThreadCall *c, uint32_t value, uint32_t error)
{
    *c->value = value;
    c->bridge->platform->last_error = error;
    return 1;
}

static int attributes(const ThreadCall *c)
{
    if (!c->a[0]) return 1;
    const uint8_t *attr = span(c, c->a[0], 12, false);
    if (!attr) return -1;
    /* Default security descriptor, no inheritable guest process handles yet. */
    return pe_u32(attr) == 12 && !pe_u32(attr + 4) && !pe_u32(attr + 8);
}

static int create_thread(ThreadCall *c)
{
    enum { SUSPENDED = 4, RESERVATION = 0x10000, DEFAULT_STACK = 1024 * 1024 };
    unsigned flags = c->a[4];
    int attr = attributes(c);
    if (attr < 0) return -1;
    if (!attr || (flags & ~(unsigned)(SUSPENDED | RESERVATION))) return failed(c, 0, 87);
    const R86PeImage *image = c->bridge->platform->image;
    uint32_t start = image->base + image->code_rva;
    if (c->a[2] < start || c->a[2] - start >= image->code_size) return failed(c, 0, 87);
    uint32_t alignment = (flags & RESERVATION) ? 65536 : 4096;
    uint32_t stack = c->a[1] ? c->a[1] : DEFAULT_STACK;
    if (stack > UINT32_MAX - alignment + 1) return failed(c, 0, 8);
    stack = (stack + alignment - 1) & ~(alignment - 1);
    if (!(flags & RESERVATION) && stack < DEFAULT_STACK) stack = DEFAULT_STACK;
    uint8_t *id = c->a[5] ? span(c, c->a[5], 4, true) : NULL;
    if (c->a[5] && !id) return -1;
    R86ThreadRequest request = {stack, c->a[2], c->a[3], (flags & SUSPENDED) != 0};
    R86GuestThread *thread = r86_thread_create(c->bridge, &request);
    if (!thread) return failed(c, 0, 8);
    if (id) r86_put_u32(id, thread->id);
    *c->value = thread->handle;
    return 1;
}

static int operate_handle(ThreadCall *c, ThreadOp op)
{
    R86ThreadBridge *bridge = c->bridge;
    R86GuestThread *thread = c->a[0] == R86_CURRENT_THREAD ? bridge->current : r86_thread_lookup(bridge, c->a[0]);
    if (!thread) return failed(c, op == RESUME ? UINT32_MAX : 0, 6);
    if (op == RESUME) {
        bool suspended = thread->suspended;
        if (!r86_thread_resume(thread)) return failed(c, UINT32_MAX, 8);
        *c->value = suspended;
        return 1;
    }
    if (op == CLOSE) {
        thread->closed = true;
        r86_thread_reap(bridge);
    } else {
        uint8_t *out = span(c, c->a[1], 4, true);
        if (!out) return -1;
        r86_put_u32(out, thread->done ? thread->exit_code : 259); /* STILL_ACTIVE */
    }
    *c->value = 1;
    return 1;
}

static void sleep_guest(R86ThreadBridge *bridge, uint32_t ms)
{
    if (!ms) { r86_threads_pause(bridge, 0); return; }
    const uint64_t end = r86_thread_host_now() + ms;
    for (;;) {
        uint64_t now = r86_thread_host_now();
        if (ms != UINT32_MAX && now >= end) return;
        uint32_t pause = ms == UINT32_MAX || end - now > 10 ? 10 : (uint32_t)(end - now);
        if (!r86_threads_pause(bridge, pause)) return;
    }
}

int r86_thread_dispatch(R86ThreadBridge *bridge, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    ThreadOp op = thread_op(name);
    if (op == THREAD_OPS) return 0;
    ThreadCall call = {.bridge=bridge, .value=value};
    unsigned words = exports[op].words;
    const uint8_t *data = words ? span(&call, args_va, 4 * words, false) : NULL;
    if (*argc < words || (words && !data)) { *value = args_va; return -1; }
    for (unsigned i = 0; i < words; ++i) call.a[i] = pe_u32(data + 4 * i);
    if (op == CLOSE && (call.a[0] & ~R86_THREAD_SERIAL) != R86_THREAD_BASE) return 0;
    *argc = words;
    *value = 0;
    switch (op) {
    case CREATE: return create_thread(&call);
    case CURRENT: *value = R86_CURRENT_THREAD; return 1;
    case SLEEP: sleep_guest(bridge, call.a[0]); return 1;
    case EXIT_PROCESS:
        bridge->platform->process->exited = 1;
        bridge->platform->process->exit_code = call.a[0];
        r86_win86_exit(call.a[0]);
        return 1;
    case EXIT_THREAD: r86_win86_exit(call.a[0]); return 1;
    default: return operate_handle(&call, op);
    }
}
