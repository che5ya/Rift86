/* Native input stays in a host MSG. Guest posts use a separate queue so their
 * DWORD arguments, including guest addresses, stay inside Rift86. */
#include "window_internal.h"
#include "pe_bytes.h"
#include "pe_resources.h"

#include <stdlib.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { MSG_BYTES = 28, ACCEL_SLOTS = 8, ACCEL_BASE = 0x78000000 };
typedef struct {
    uint16_t id;
    uintptr_t native;
} Accel;

struct R86WindowQueue {
    uint8_t guest[MSG_BYTES];
    const void *reader;
    int dispatch_guest;
    int quit;
    uint32_t exit_code;
    R86PostedQueue posted;
    Accel accelerators[ACCEL_SLOTS];
#ifdef _WIN32
    MSG msg;
#endif
};

void r86_window_queue_forget(R86WindowBridge *b, uint32_t hwnd)
{
    if (b->queue) r86_window_posts_forget(&b->queue->posted, hwnd);
}

void r86_window_queue_close(R86WindowBridge *b)
{
    if (!b->queue) return;
    r86_window_posts_forget(&b->queue->posted, 0);
#ifdef _WIN32
    for (unsigned i = 0; i < ACCEL_SLOTS; ++i) {
        if (b->queue->accelerators[i].native)
            DestroyAcceleratorTable((HACCEL)b->queue->accelerators[i].native);
    }
#endif
    free(b->queue);
    b->queue = NULL;
}

static int fault(uint32_t *value, uint32_t va)
{
    *value = va;
    return -1;
}

static uint32_t load_accelerators(R86WindowBridge *b, const uint32_t *a)
{
    if (a[0] != b->image->base || !a[1] || a[1] > UINT16_MAX) return 0;
    struct R86WindowQueue *queue = b->queue;
    unsigned index = 0;
    while (index < ACCEL_SLOTS && queue->accelerators[index].id) {
        if (queue->accelerators[index].id == a[1]) return ACCEL_BASE + index;
        ++index;
    }
    if (index == ACCEL_SLOTS) return 0;
    uint16_t language = 0x0409;
#ifdef _WIN32
    language = GetThreadUILanguage();
#endif
    R86PeResource resource;
    if (r86_pe_resource(b->image, 9, (uint16_t)a[1], language, &resource) ||
        !resource.size || resource.size % 8 || resource.size > 8 * 256) return 0;
    uintptr_t table = 1;
    const uint8_t *raw = b->image->bytes + resource.data_rva;
    unsigned count = resource.size / 8;
#ifdef _WIN32
    ACCEL entries[256];
#endif
    for (unsigned i = 0; i < count; ++i) {
        uint16_t flags = pe_u16(raw + i * 8);
        if ((flags & ~0x9fu) || ((flags & 0x80) != (i + 1 == count ? 0x80 : 0))) return 0;
#ifdef _WIN32
        entries[i] = (ACCEL){(BYTE)(flags & 0x1f), pe_u16(raw + i*8 + 2), pe_u16(raw + i*8 + 4)};
#endif
    }
#ifdef _WIN32
    table = (uintptr_t)CreateAcceleratorTableW(entries, (int)count);
    if (!table) return 0;
#endif
    queue->accelerators[index] = (Accel){(uint16_t)a[1], table};
    return ACCEL_BASE + index;
}

#ifdef _WIN32
static uint32_t guest_window(R86WindowBridge *b, HWND native)
{
    if (native && b->objects) {
        for (unsigned i = 0; i < R86_WINDOWS; ++i) {
            R86Window *w = b->objects->windows + i;
            if (w->host.window == native && r86_window_host_live(&w->host)) return w->hwnd;
        }
    }
    return 0;
}

static void native_fields(R86WindowBridge *b, const MSG *msg, uint32_t *fields)
{
    bool scalar = msg->message == WM_QUIT || msg->message == WM_CLOSE ||
                  (msg->message == WM_COMMAND && !msg->lParam) ||
                  (msg->message >= WM_KEYFIRST && msg->message <= WM_KEYLAST);
    fields[0] = guest_window(b, msg->hwnd);
    fields[1] = msg->message;
    fields[2] = scalar ? (uint32_t)msg->wParam : 0;
    fields[3] = scalar ? (uint32_t)msg->lParam : 0;
    fields[4] = msg->time;
    fields[5] = (uint32_t)msg->pt.x;
    fields[6] = (uint32_t)msg->pt.y;
}
#endif

typedef struct {
    uint32_t fields[7];
    bool dispatch_guest;
#ifdef _WIN32
    MSG native;
#endif
} Message;

/* 1 means a message was read, 0 means no match, -1 means an invalid filter. */
static int next_message(R86WindowBridge *b, const uint32_t *a, bool peek, Message *message)
{
    for (;;) {
        R86Window *filter = r86_window_lookup(b, a[1]);
        if (a[1] && !filter) return -1;
        if (r86_window_take_post(b, &b->queue->posted, a, !peek || (a[4] & 1), message->fields)) {
            message->dispatch_guest = true;
            return 1;
        }
        bool worker = b->active_workers && *b->active_workers;
#ifdef _WIN32
        HWND hwnd = filter ? filter->host.window : NULL;
        if (!peek && !worker) {
            if (GetMessageW(&message->native, hwnd, a[2], a[3]) < 0) return -1;
        } else if (!PeekMessageW(&message->native, hwnd, a[2], a[3], peek ? a[4] : PM_REMOVE)) {
            if (peek) return 0;
            if (b->callback_error.status != R86_RETURNED || !b->idle(b->idle_context, 2)) return -1;
            continue;
        }
        native_fields(b, &message->native, message->fields);
        if (message->native.message == WM_TIMER && !message->native.lParam) {
            R86Window *owner = r86_window_lookup(b, message->fields[0]);
            message->dispatch_guest = r86_window_timer_id(owner, message->native.wParam, &message->fields[2]);
        }
        return 1;
#else
        if (b->queue->quit) {
            message->fields[1] = 0x12;
            message->fields[2] = b->queue->exit_code;
            if (!peek || (a[4] & 1)) b->queue->quit = 0;
            return 1;
        }
        if (peek || !worker) return 0;
        if (!b->idle(b->idle_context, 2)) return -1;
#endif
    }
}

static _Thread_local char message_reader;

static int get_message(R86WindowBridge *b, const uint32_t *a, bool peek, uint32_t *value)
{
    uint8_t *out = r86_process_span(b->process, a[0], MSG_BYTES, 1);
    if (!out) return fault(value, a[0]);
    Message msg = {0};
    int read = next_message(b, a, peek, &msg);
    if (b->callback_error.status != R86_RETURNED)
        return fault(value, b->callback_error.instruction_address);
    if (read <= 0) { *value = peek ? 0 : (uint32_t)read; return 1; }
    if (b->trace && msg.fields[1] == 0x10 && (!peek || (a[4] & 1)))
        fprintf(stderr, "stage=queue action=close status=read hwnd=0x%08x\n", (unsigned)msg.fields[0]);
    struct R86WindowQueue *q = b->queue;
    q->reader = &message_reader;
    q->dispatch_guest = msg.dispatch_guest;
#ifdef _WIN32
    q->msg = msg.native;
#endif
    for (unsigned i = 0; i < sizeof msg.fields / sizeof msg.fields[0]; ++i)
        r86_put_u32(q->guest + i * 4, msg.fields[i]);
    memcpy(out, q->guest, sizeof q->guest);
    *value = peek || msg.fields[1] != 0x12;
    return 1;
}

enum { LOAD_ACCEL, GET_MSG, TRANSLATE_MSG, DISPATCH_MSG, TRANSLATE_ACCEL, POST_QUIT,
       PEEK_MSG, POST_MSG, SET_TIMER, KILL_TIMER };
static int handle_message(R86WindowBridge *b, unsigned op, const uint32_t *a, uint32_t *value)
{
    uint32_t va = a[op == TRANSLATE_ACCEL ? 2 : 0];
    const uint8_t *msg = r86_process_span(b->process, va, MSG_BYTES, 0);
    if (!msg) return fault(value, va);
    struct R86WindowQueue *queue = b->queue;
    if (queue->reader != &message_reader || memcmp(msg, queue->guest, sizeof queue->guest)) return 1;
    if (queue->dispatch_guest) {
        if (op != DISPATCH_MSG) return 1;
        uint32_t fields[4];
        for (unsigned i = 0; i < 4; ++i) fields[i] = pe_u32(msg + i * 4);
        queue->reader = NULL;
        return r86_window_deliver_queued(b, fields, value);
    }
#ifdef _WIN32
    if (op == TRANSLATE_ACCEL) {
        uint32_t index = a[1] - ACCEL_BASE;
        R86Window *w = r86_window_lookup(b, a[0]);
        if (w && index < ACCEL_SLOTS && queue->accelerators[index].native) {
            *value = (uint32_t)TranslateAcceleratorW(w->host.window,
                        (HACCEL)queue->accelerators[index].native, &queue->msg);
            if (*value) queue->reader = NULL;
        }
    } else if (op == TRANSLATE_MSG) {
        *value = TranslateMessage(&queue->msg) != 0;
    } else {
        MSG copy = queue->msg;
        queue->reader = NULL;
        uint32_t original = pe_u32(queue->guest);
        if (!copy.hwnd || (original && guest_window(b, copy.hwnd) == original))
            *value = (uint32_t)DispatchMessageW(&copy);
    }
#endif
    return b->callback_error.status == R86_RETURNED ? 1 : -1;
}

int r86_window_queue_dispatch(R86WindowBridge *b, const char *name, uint32_t va,
                               uint32_t *argc, uint32_t *value)
{
    static const struct { const char *name; unsigned words; } exports[] = {
        [LOAD_ACCEL] = {"LoadAcceleratorsW", 2}, [GET_MSG] = {"GetMessageW", 4},
        [TRANSLATE_MSG] = {"TranslateMessage", 1}, [DISPATCH_MSG] = {"DispatchMessageW", 1},
        [TRANSLATE_ACCEL] = {"TranslateAcceleratorW", 3}, [POST_QUIT] = {"PostQuitMessage", 1},
        [PEEK_MSG] = {"PeekMessageW", 5}, [POST_MSG] = {"PostMessageW", 4},
        [SET_TIMER] = {"SetTimer", 4}, [KILL_TIMER] = {"KillTimer", 2}
    };
    unsigned op = 0;
    while (op < sizeof exports / sizeof exports[0] && strcmp(name, exports[op].name)) ++op;
    if (op == sizeof exports / sizeof exports[0] || !b->process) return 0;
    unsigned words = exports[op].words;
    const uint8_t *frame = r86_process_span(b->process, va, words * 4, 0);
    if (*argc < words || !frame) return fault(value, va);
    uint32_t a[5];
    for (unsigned i = 0; i < words; ++i) a[i] = pe_u32(frame + i * 4);
    *argc = words;
    *value = 0;
    if (op == SET_TIMER || op == KILL_TIMER) {
        *value = r86_window_timer(b, a, op == SET_TIMER);
        return 1;
    }
    if (!b->queue) b->queue = calloc(1, sizeof *b->queue);
    if (!b->queue) return 0;
    switch (op) {
    case LOAD_ACCEL: *value = load_accelerators(b, a); return 1;
    case GET_MSG: case PEEK_MSG: return get_message(b, a, op == PEEK_MSG, value);
    case POST_MSG: *value = r86_window_post(b, &b->queue->posted, a); return 1;
    case POST_QUIT:
#ifdef _WIN32
        PostQuitMessage((int32_t)a[0]);
#else
        b->queue->quit = 1;
        b->queue->exit_code = a[0];
#endif
        return 1;
    default: return handle_message(b, op, a, value);
    }
}
