/* Translate i386 handles, arguments and string pointers at the Windows boundary. */
#include "process_event.h"
#include "pe_bytes.h"
#include "process_thread.h"

#include <stdlib.h>
#include <string.h>

#define EVENT_BASE UINT32_C(0x79000000)
#define EVENT_SERIAL_MAX UINT32_C(0x00ffffff)

struct R86EventHandle {
    uint32_t id;
    uintptr_t host;
    R86EventHandle *next;
};

typedef enum { CREATE_A, CREATE_W, OPEN_A, OPEN_W, SET, RESET,
               WAIT_ONE, WAIT_ONE_EX, WAIT_MANY, WAIT_MANY_EX, CLOSE, EVENT_OPS } EventOp;
static const struct { const char *name; unsigned words; } exports[EVENT_OPS] = {
    [CREATE_A] = {"CreateEventA", 4}, [CREATE_W] = {"CreateEventW", 4},
    [OPEN_A] = {"OpenEventA", 3}, [OPEN_W] = {"OpenEventW", 3},
    [SET] = {"SetEvent", 1}, [RESET] = {"ResetEvent", 1},
    [WAIT_ONE] = {"WaitForSingleObject", 2}, [WAIT_ONE_EX] = {"WaitForSingleObjectEx", 3},
    [WAIT_MANY] = {"WaitForMultipleObjects", 4}, [WAIT_MANY_EX] = {"WaitForMultipleObjectsEx", 5},
    [CLOSE] = {"CloseHandle", 1}
};

typedef struct {
    R86EventBridge *bridge;
    uint32_t a[5];
    uint32_t *value;
} EventCall;

static EventOp event_op(const char *name)
{
    for (EventOp op = CREATE_A; op < EVENT_OPS; ++op)
        if (!strcmp(name, exports[op].name)) return op;
    return EVENT_OPS;
}

bool r86_event_supported(const char *name)
{
    return event_op(name) < CLOSE; /* CloseHandle is also exported by the file bridge. */
}

static const uint8_t *event_input(const EventCall *call, uint32_t va, size_t size)
{
    const uint8_t *data = r86_process_span(call->bridge->platform->process, va, size, 0);
    if (!data) *call->value = va;
    return data;
}

static int finish(const EventCall *call, uint32_t value, uint32_t error)
{
    *call->value = value;
    if (error) call->bridge->platform->last_error = error;
    return 1;
}

static R86EventHandle **lookup_event(R86EventBridge *bridge, uint32_t id)
{
    R86EventHandle **link = &bridge->handles;
    while (*link && (*link)->id != id) link = &(*link)->next;
    return link;
}

/* Read individual units, including unaligned UTF-16, into host-aligned storage. */
static int event_name(const EventCall *call, uint32_t va, bool wide, R86EventName *out)
{
    unsigned width = wide ? 2 : 1;
    for (unsigned i = 0; i < R86_EVENT_NAME_UNITS; ++i) {
        if ((uint64_t)va + i * width + width - 1 > UINT32_MAX) { *call->value = va; return -1; }
        const uint8_t *unit = event_input(call, va + i * width, width);
        if (!unit) return -1;
        if (wide) { if (!(out->wide[i] = pe_u16(unit))) return 0; }
        else if (!(out->ansi[i] = (char)*unit)) return 0;
    }
    return 206;
}

static int event_open(EventCall *call, EventOp op)
{
    bool open = op == OPEN_A || op == OPEN_W;
    bool inherit = open && call->a[1];
    if (!open && call->a[0]) {
        const uint8_t *attributes = event_input(call, call->a[0], 12);
        if (!attributes) return -1;
        /* SECURITY_ATTRIBUTES32 with the default descriptor. Guest ACLs are not marshaled. */
        if (pe_u32(attributes) != 12 || pe_u32(attributes + 4)) return finish(call, 0, 87);
        inherit = pe_u32(attributes + 8) != 0;
    }
    R86EventName name = {.wide = {0}};
    uint32_t va = call->a[open ? 2 : 3];
    R86EventRequest request = {.name = va ? &name : NULL, .wide = op == CREATE_W || op == OPEN_W,
                               .manual = call->a[1] != 0, .signaled = call->a[2] != 0,
                               .open = open, .inherit = inherit, .access = call->a[0]};
    if (open && !va) return finish(call, 0, 87);
    if (va) {
        int status = event_name(call, va, request.wide, &name);
        if (status < 0) return -1;
        if (status) return finish(call, 0, (uint32_t)status);
    }
    R86EventBridge *bridge = call->bridge;
    if (bridge->serial == EVENT_SERIAL_MAX) return finish(call, 0, 1450);
    R86EventHandle *entry = malloc(sizeof *entry);
    if (!entry) return finish(call, 0, 8);
    uint32_t error = 0;
    uintptr_t handle = r86_event_host_open(&bridge->host, &request, &error);
    if (!handle) { free(entry); return finish(call, 0, error); }
    *entry = (R86EventHandle){EVENT_BASE + ++bridge->serial, handle, bridge->handles};
    bridge->handles = entry;
    if (!open) bridge->platform->last_error = error;
    return finish(call, entry->id, 0);
}

static uint32_t wait_once(R86EventBridge *bridge, R86EventWait *wait, const uint32_t *ids, uint32_t *error)
{
    for (unsigned i = 0; i < wait->count; ++i) {
        R86EventHandle *entry = *lookup_event(bridge, ids[i]);
        uintptr_t handle = entry ? entry->host : r86_threads_wait_handle(bridge->threads, ids[i]);
        if (!handle) { *error = 6; return R86_WAIT_FAILED; }
        for (unsigned j = 0; j < i; ++j)
            if (wait->handles[j] == handle) { *error = 87; return R86_WAIT_FAILED; }
        wait->handles[i] = handle;
    }
    return r86_event_host_wait(wait, error);
}

static int wait_guest(EventCall *call, R86EventWait *wait, const uint32_t *ids)
{
    const uint32_t timeout = wait->timeout;
    R86ThreadBridge *threads = call->bridge->threads;
    const bool cooperative = timeout && threads && threads->running;
    const uint64_t end = cooperative ? r86_thread_host_now() + timeout : 0;
    if (cooperative) wait->timeout = 0;
    for (;;) {
        uint32_t error = 0;
        uint32_t result = wait_once(call->bridge, wait, ids, &error);
        if (!cooperative || result != 258) return finish(call, result, error);
        uint64_t now = r86_thread_host_now();
        if (timeout != UINT32_MAX && now >= end) return finish(call, 258, 0);
        uint32_t pause = timeout == UINT32_MAX || end - now > 2 ? 2 : (uint32_t)(end - now);
        if (!r86_threads_pause(threads, pause)) return finish(call, R86_WAIT_FAILED, 0);
    }
}

static int event_wait(EventCall *call, EventOp op)
{
    bool many = op == WAIT_MANY || op == WAIT_MANY_EX;
    R86EventWait wait = {.count = many ? call->a[0] : 1, .timeout = call->a[many ? 3 : 1],
                         .all = many && call->a[2],
                         .alertable = (op == WAIT_ONE_EX && call->a[2]) || (op == WAIT_MANY_EX && call->a[4])};
    if (!wait.count || wait.count > R86_WAIT_MAX_HANDLES) return finish(call, R86_WAIT_FAILED, 87);
    const uint8_t *ids = many ? event_input(call, call->a[1], 4 * wait.count) : NULL;
    if (many && !ids) return -1;
    uint32_t captured[R86_WAIT_MAX_HANDLES];
    for (unsigned i = 0; i < wait.count; ++i) captured[i] = many ? pe_u32(ids + 4 * i) : call->a[0];
    return wait_guest(call, &wait, captured);
}

static int event_handle(EventCall *call, EventOp op)
{
    R86EventHandle **link = lookup_event(call->bridge, call->a[0]);
    R86EventHandle *entry = *link;
    if (!entry) return finish(call, 0, 6);
    if (op != CLOSE) {
        uint32_t error = r86_event_host_signal(entry->host, op == SET);
        return finish(call, error == 0, error);
    }
    uint32_t error = r86_event_host_close(&call->bridge->host, entry->host);
    if (error) return finish(call, 0, error);
    *link = entry->next;
    free(entry);
    return finish(call, 1, 0);
}

int r86_event_dispatch(R86EventBridge *bridge, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value)
{
    EventOp op = event_op(name);
    if (op == EVENT_OPS) return 0;
    EventCall call = {.bridge = bridge, .value = value};
    unsigned words = exports[op].words;
    if (*argc < words) { *value = args_va; return -1; }
    const uint8_t *data = event_input(&call, args_va, 4 * words);
    if (!data) return -1;
    for (unsigned i = 0; i < words; ++i) call.a[i] = pe_u32(data + 4 * i);
    if (op == CLOSE && (call.a[0] & ~EVENT_SERIAL_MAX) != EVENT_BASE) return 0;
    *argc = words;
    if (op <= OPEN_W) return event_open(&call, op);
    if (op >= WAIT_ONE && op <= WAIT_MANY_EX) return event_wait(&call, op);
    return event_handle(&call, op);
}

void r86_event_close(R86EventBridge *bridge)
{
    while (bridge->handles) {
        R86EventHandle *entry = bridge->handles;
        bridge->handles = entry->next;
        r86_event_host_close(&bridge->host, entry->host);
        free(entry);
    }
}
