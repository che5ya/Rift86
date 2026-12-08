/* Translate only messages removed from this thread's native queue. A guest
 * MSG never becomes a native HWND, callback pointer, or borrowed LPARAM. */
#include "window_internal.h"
#include "pe_bytes.h"
#include "pe_resources.h"

#include <stdlib.h>
#include <stdbool.h>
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
    int valid;
    int quit;
    uint32_t exit_code;
    Accel accelerators[ACCEL_SLOTS];
#ifdef _WIN32
    MSG msg;
#endif
};

void r86_window_queue_close(R86WindowBridge *b)
{
    if (!b->queue) return;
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

static int next_message(R86WindowBridge *b, MSG *msg, HWND hwnd, const uint32_t *args)
{
    while (b->active_workers && *b->active_workers) {
        if (PeekMessageW(msg, hwnd, args[2], args[3], PM_REMOVE)) return msg->message != WM_QUIT;
        if (b->callback_error.status != R86_RETURNED || !b->idle(b->idle_context, 2)) return -1;
    }
    return GetMessageW(msg, hwnd, args[2], args[3]);
}
#endif

static int get_message(R86WindowBridge *b, const uint32_t *a, uint32_t *value)
{
    uint8_t *out = r86_process_span(b->process, a[0], MSG_BYTES, 1);
    if (!out) return fault(value, a[0]);
    struct R86WindowQueue *queue = b->queue;
    queue->valid = 0;
    memset(queue->guest, 0, sizeof queue->guest);
#ifdef _WIN32
    R86Window *filter = r86_window_lookup(b, a[1]);
    *value = UINT32_MAX;
    if (a[1] && !filter) return 1;
    HWND hwnd = filter ? filter->host.window : NULL;
    int result = next_message(b, &queue->msg, hwnd, a);
    if (b->callback_error.status != R86_RETURNED) return -1;
    *value = (uint32_t)result;
    if (result < 0) return 1;
    const MSG *msg = &queue->msg;
    bool scalar = msg->message == WM_QUIT || msg->message == WM_CLOSE ||
                  (msg->message == WM_COMMAND && !msg->lParam) ||
                  (msg->message >= WM_KEYFIRST && msg->message <= WM_KEYLAST);
    const uint32_t fields[] = {
        guest_window(b, msg->hwnd), msg->message,
        scalar ? (uint32_t)msg->wParam : 0, scalar ? (uint32_t)msg->lParam : 0, msg->time,
        (uint32_t)msg->pt.x, (uint32_t)msg->pt.y
    };
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i)
        r86_put_u32(queue->guest + i * 4, fields[i]);
#else
    if (!queue->quit) return 0; /* This backend has no desktop input. */
    r86_put_u32(queue->guest + 4, 0x12);
    r86_put_u32(queue->guest + 8, queue->exit_code);
    *value = 0;
#endif
    memcpy(out, queue->guest, sizeof queue->guest);
    queue->valid = 1;
    return 1;
}

enum { LOAD_ACCEL, GET_MSG, TRANSLATE_MSG, DISPATCH_MSG, TRANSLATE_ACCEL, POST_QUIT };
static int handle_message(R86WindowBridge *b, unsigned op, const uint32_t *a, uint32_t *value)
{
    uint32_t va = a[op == TRANSLATE_ACCEL ? 2 : 0];
    const uint8_t *msg = r86_process_span(b->process, va, MSG_BYTES, 0);
    if (!msg) return fault(value, va);
    struct R86WindowQueue *queue = b->queue;
    if (!queue->valid || memcmp(msg, queue->guest, sizeof queue->guest)) return 1;
#ifdef _WIN32
    if (op == TRANSLATE_ACCEL) {
        uint32_t index = a[1] - ACCEL_BASE;
        R86Window *w = r86_window_lookup(b, a[0]);
        if (w && index < ACCEL_SLOTS && queue->accelerators[index].native) {
            *value = (uint32_t)TranslateAcceleratorW(w->host.window,
                        (HACCEL)queue->accelerators[index].native, &queue->msg);
            if (*value) queue->valid = 0;
        }
    } else if (op == TRANSLATE_MSG) {
        *value = TranslateMessage(&queue->msg) != 0;
    } else {
        MSG copy = queue->msg;
        queue->valid = 0;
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
        [TRANSLATE_ACCEL] = {"TranslateAcceleratorW", 3}, [POST_QUIT] = {"PostQuitMessage", 1}
    };
    unsigned op = 0;
    while (op < sizeof exports / sizeof exports[0] && strcmp(name, exports[op].name)) ++op;
    if (op == sizeof exports / sizeof exports[0] || !b->process) return 0;
    unsigned words = exports[op].words;
    const uint8_t *frame = r86_process_span(b->process, va, words * 4, 0);
    if (*argc < words || !frame) return fault(value, va);
    uint32_t a[4];
    for (unsigned i = 0; i < words; ++i) a[i] = pe_u32(frame + i * 4);
    *argc = words;
    *value = 0;
    if (!b->queue) b->queue = calloc(1, sizeof *b->queue);
    if (!b->queue) return 0;
    switch (op) {
    case LOAD_ACCEL: *value = load_accelerators(b, a); return 1;
    case GET_MSG: return get_message(b, a, value);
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
