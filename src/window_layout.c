/* Guest HDWPs contain only window IDs and geometry until EndDeferWindowPos.
 * A discarded guest batch therefore never leaves a pending USER32 HDWP. */
#include "window_internal.h"
#include "pe_bytes.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

typedef struct { uint32_t a[7]; } Position;
typedef struct R86WindowBatch {
    struct R86WindowBatch *next;
    Position *items;
    size_t count, capacity;
    const char *owner;
    uint32_t id, parent;
} WindowBatch;
static _Thread_local char thread_identity;

static void free_batch(WindowBatch *batch)
{
    free(batch->items);
    free(batch);
}

void r86_window_layout_close(R86WindowBridge *b)
{
    while (b->layouts) {
        WindowBatch *batch = b->layouts;
        b->layouts = batch->next;
        free_batch(batch);
    }
}

static bool reserve(WindowBatch *batch, size_t capacity)
{
    if (capacity > INT32_MAX || capacity > SIZE_MAX / sizeof *batch->items) return false;
    Position *items = realloc(batch->items, capacity * sizeof *items);
    if (!items) return false;
    batch->items = items;
    batch->capacity = capacity;
    return true;
}

static uint32_t begin(R86WindowBridge *b, uint32_t requested)
{
    if ((int32_t)requested < 0) return 0;
    if (!b->next_layout) b->next_layout = 0x76000000;
    if (b->next_layout == 0x77000000) return 0;
    WindowBatch *batch = calloc(1, sizeof *batch);
    if (!batch) return 0;
    // The allocation hint is bounded by our number of live windows, then grows on demand.
    size_t capacity = requested > R86_WINDOWS ? R86_WINDOWS : requested ? requested : 8;
    if (!reserve(batch, capacity)) { free_batch(batch); return 0; }
    batch->owner = &thread_identity;
    batch->id = b->next_layout++;
    batch->next = b->layouts;
    b->layouts = batch;
    return batch->id;
}

static WindowBatch **find_slot(R86WindowBridge *b, uint32_t id)
{
    WindowBatch **slot = &b->layouts;
    while (*slot && ((*slot)->id != id || (*slot)->owner != &thread_identity)) slot = &(*slot)->next;
    return slot;
}

static R86Window *lookup_position(R86WindowBridge *b, const uint32_t *a, uintptr_t *after)
{
    R86Window *w = r86_window_lookup(b, a[0]);
    return w && r86_window_position_target(w, a[1], a[6], after) ? w : NULL;
}

static uint32_t defer(R86WindowBridge *b, WindowBatch **slot, const uint32_t *a)
{
    WindowBatch *batch = *slot;
    uintptr_t after;
    R86Window *w = lookup_position(b, a, &after);
    bool valid = w && (!batch->count || w->parent == batch->parent);
    if (!valid || (batch->count == batch->capacity && !reserve(batch, batch->capacity * 2))) {
        *slot = batch->next;
        free_batch(batch);
        return 0;
    }
    batch->parent = w->parent;
    memcpy(batch->items[batch->count++].a, a, sizeof batch->items[0].a);
    return batch->id;
}

static bool apply(R86WindowBridge *b, const WindowBatch *batch)
{
    for (size_t i = 0; i < batch->count; ++i) {
        uintptr_t after;
        const R86Window *w = lookup_position(b, batch->items[i].a, &after);
        if (!w || w->parent != batch->parent) return false;
    }
    if (!batch->count) return true;
#ifdef _WIN32
    HDWP native = BeginDeferWindowPos((int)batch->count);
    if (!native) return false;
    for (size_t i = 0; i < batch->count; ++i) {
        const uint32_t *a = batch->items[i].a;
        uintptr_t after;
        R86Window *w = lookup_position(b, a, &after);
        native = DeferWindowPos(native, w->host.window, (HWND)after, (int32_t)a[2], (int32_t)a[3],
                                (int32_t)a[4], (int32_t)a[5], a[6]);
        if (!native) return false;
    }
    return EndDeferWindowPos(native) != 0;
#else
    for (size_t i = 0; i < batch->count; ++i) {
        const uint32_t *a = batch->items[i].a;
        r86_window_position(r86_window_lookup(b, a[0]), a);
    }
    return true;
#endif
}

int r86_window_layout_dispatch(R86WindowBridge *b, const char *name, uint32_t va,
                               uint32_t *argc, uint32_t *value)
{
    if (!b->process) return 0;
    bool start = !strcmp(name, "BeginDeferWindowPos"), add = !strcmp(name, "DeferWindowPos");
    if (!start && !add && strcmp(name, "EndDeferWindowPos")) return 0;
    unsigned words = add ? 8 : 1;
    const uint8_t *frame = r86_process_span(b->process, va, words * 4, 0);
    if (*argc < words || !frame) { *value = va; return -1; }
    *argc = words;
    uint32_t id = pe_u32(frame);
    if (start) { *value = begin(b, id); return 1; }
    *value = 0;
    WindowBatch **slot = find_slot(b, id);
    WindowBatch *batch = *slot;
    if (!batch) return 1;
    if (add) {
        uint32_t args[7];
        for (size_t i = 0; i < 7; ++i) args[i] = pe_u32(frame + 4 * (i + 1));
        *value = defer(b, slot, args);
    } else {
        *slot = batch->next; /* A synchronous WM_SIZE can enter another layout. */
        *value = apply(b, batch);
        free_batch(batch);
    }
    return 1;
}
