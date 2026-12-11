/* Map guest focus and class cursor operations to owned windows. A cursor
 * override applies on client-area WM_SETCURSOR without replacing host classes. */
#include "window_internal.h"
#include "pe_bytes.h"

#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { GET_CLASS, SET_CLASS, GET_FOCUS, SET_FOCUS, HIDE_CARET, SHOW_CARET, GET_FOREGROUND };
static const struct { const char *name; unsigned words; } input_api[] = {
    {"GetClassLongW", 2}, {"SetClassLongW", 3}, {"GetFocus", 0},
    {"SetFocus", 1}, {"HideCaret", 1}, {"ShowCaret", 1}, {"GetForegroundWindow", 0}
};

static R86ClassCursor *class_cursor(R86Window *w)
{
    if (w->wc) return &w->wc->cursor_override;
    return &w->bridge->objects->control_cursors[w->host.control];
}

void r86_window_apply_class_cursor(R86Window *w)
{
    const R86ClassCursor *cursor = class_cursor(w);
    uintptr_t native;
    if (!cursor->active || !r86_icons_host(w->bridge->icons, cursor->id, 1, &native)) return;
    w->host.class_cursor = native;
    w->host.override_cursor = 1;
}

static int read_cursor(R86Window *w, const R86ClassCursor *cursor, uint32_t *value)
{
    if (cursor->active || w->wc) {
        *value = cursor->active ? cursor->id : w->wc->cursor;
        return 1;
    }
#ifdef _WIN32
    uintptr_t native = (uintptr_t)GetClassLongPtrW(w->host.window, GCLP_HCURSOR);
    return r86_icons_borrow_cursor(w->bridge->icons, native, value);
#else
    return 1;
#endif
}

static int class_long(R86Window *w, uint32_t id, int set, uint32_t *value)
{
    if (!w) return 1;
    R86ClassCursor *cursor = class_cursor(w);
    uintptr_t native;
    if (set && !r86_icons_host(w->bridge->icons, id, 1, &native)) return 1;
    if (!read_cursor(w, cursor, value) || !set) return 1;
    *cursor = (R86ClassCursor){id, 1};
    for (unsigned i = 0; i < R86_WINDOWS; ++i) {
        R86Window *other = w->bridge->objects->windows + i;
        if (other->wc == w->wc && other->host.control == w->host.control &&
            r86_window_host_live(&other->host)) r86_window_apply_class_cursor(other);
    }
    return 1;
}

#ifdef _WIN32
static uint32_t focus_id(R86WindowBridge *b, HWND native)
{
    if (!native || !b->objects) return 0;
    for (unsigned i = 0; i < R86_WINDOWS; ++i) {
        R86Window *w = b->objects->windows + i;
        if (w->host.window == native && r86_window_host_live(&w->host)) return w->hwnd;
    }
    return 0;
}
#endif

static uint32_t focus(R86WindowBridge *b, R86Window *w, unsigned op)
{
#ifdef _WIN32
    HWND native = w ? w->host.window : NULL;
    if (op == GET_FOCUS) return focus_id(b, GetFocus());
    if (op == SET_FOCUS) return focus_id(b, SetFocus(native));
    if (op == GET_FOREGROUND) return focus_id(b, GetForegroundWindow());
    return (op == HIDE_CARET ? HideCaret(native) : ShowCaret(native)) != 0;
#else
    if (op != GET_FOCUS && op != SET_FOCUS) return 0;
    uint32_t previous = r86_window_lookup(b, b->focused_window) ? b->focused_window : 0;
    if (op == SET_FOCUS) b->focused_window = w ? w->hwnd : 0;
    return previous;
#endif
}

int r86_window_input_dispatch(R86WindowBridge *b, const char *name, uint32_t va,
                               uint32_t *argc, uint32_t *value)
{
    if (!b->process) return 0;
    unsigned op = 0;
    while (op < sizeof input_api / sizeof input_api[0] && strcmp(name, input_api[op].name)) ++op;
    if (op == sizeof input_api / sizeof input_api[0]) return 0;
    unsigned words = input_api[op].words;
    const uint8_t *a = words ? r86_process_span(b->process, va, words * 4, 0) : NULL;
    if (*argc < words || (words && !a)) { *value = va; return -1; }
    if (op <= SET_CLASS && (int32_t)pe_u32(a + 4) != -12) return 0; /* GCLP_HCURSOR */
    uint32_t hwnd = words ? pe_u32(a) : 0;
    R86Window *w = r86_window_lookup(b, hwnd);
    *argc = words;
    *value = 0;
    if (op <= SET_CLASS) return class_long(w, op == SET_CLASS ? pe_u32(a + 8) : 0, op == SET_CLASS, value);
    if (!hwnd || w) *value = focus(b, w, op);
    return 1;
}
