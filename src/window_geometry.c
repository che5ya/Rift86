#include "window_internal.h"
#include "pe_bytes.h"

#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { CLIENT_RECT, WINDOW_RECT, INVALIDATE, MOVE, POSITION, SHOW, VISIBLE, UPDATE, TITLE, READ_TITLE, TITLE_LENGTH,
       GET_SCROLL, SET_SCROLL, SHOW_SCROLL, SCROLL_POS, PLACEMENT, ZOOMED, ICONIC, SCROLL_WINDOW,
       SCREEN_TO_CLIENT };
static const struct { const char *name; unsigned words; } geometry[] = {
    [CLIENT_RECT] = {"GetClientRect", 2}, [WINDOW_RECT] = {"GetWindowRect", 2},
    [INVALIDATE] = {"InvalidateRect", 3}, [MOVE] = {"MoveWindow", 6},
    [POSITION] = {"SetWindowPos", 7}, [SHOW] = {"ShowWindow", 2},
    [VISIBLE] = {"IsWindowVisible", 1}, [UPDATE] = {"UpdateWindow", 1},
    [TITLE] = {"SetWindowTextW", 2}, [READ_TITLE] = {"GetWindowTextW", 3},
    [TITLE_LENGTH] = {"GetWindowTextLengthW", 1}, [GET_SCROLL] = {"GetScrollInfo", 3},
    [SET_SCROLL] = {"SetScrollInfo", 4}, [PLACEMENT] = {"GetWindowPlacement", 2},
    [SHOW_SCROLL] = {"ShowScrollBar", 3}, [SCROLL_POS] = {"GetScrollPos", 2},
    [ZOOMED] = {"IsZoomed", 1}, [ICONIC] = {"IsIconic", 1},
    [SCROLL_WINDOW] = {"ScrollWindow", 5}, [SCREEN_TO_CLIENT] = {"ScreenToClient", 2}
};

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static int rectangle(R86Window *w, int client, uint32_t address, uint32_t *value)
{
    uint8_t *out = r86_process_span(w->bridge->process, address, 16, 1);
    if (!out) return fault(value, address);
#ifdef _WIN32
    RECT rect;
    if (!(client ? GetClientRect(w->host.window, &rect) : GetWindowRect(w->host.window, &rect)))
        return 1;
    const int32_t coords[] = {rect.left, rect.top, rect.right, rect.bottom};
#else
    uint32_t x = 0, y = 0;
    for (R86Window *parent = w; !client && parent;
         parent = r86_window_lookup(w->bridge, parent->parent)) {
        x += (uint32_t)parent->x;
        y += (uint32_t)parent->y;
    }
    const uint32_t coords[] = {x, y, x + (uint32_t)w->width, y + (uint32_t)w->height};
#endif
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(out + i * 4, (uint32_t)coords[i]);
    *value = 1;
    return 1;
}

static int invalidate(R86Window *w, const uint32_t *a, uint32_t *value)
{
    const uint8_t *guest = NULL;
    if (a[1]) {
        guest = r86_process_span(w->bridge->process, a[1], 16, 0);
        if (!guest) return fault(value, a[1]);
    }
#ifdef _WIN32
    RECT rect;
    if (guest) rect = (RECT){(int32_t)pe_u32(guest), (int32_t)pe_u32(guest + 4),
                              (int32_t)pe_u32(guest + 8), (int32_t)pe_u32(guest + 12)};
    *value = InvalidateRect(w->host.window, guest ? &rect : NULL, a[2] != 0) != 0;
#else
    *value = 1; /* The headless backend has no drawing surface. */
#endif
    return 1;
}

static int screen_to_client(R86Window *w, uint32_t va, uint32_t *value)
{
    uint8_t *out = r86_process_span(w->bridge->process, va, 8, 1);
    if (!out) return fault(value, va);
    uint32_t x = pe_u32(out), y = pe_u32(out + 4);
#ifdef _WIN32
    POINT point = {(int32_t)x, (int32_t)y};
    if (!ScreenToClient(w->host.window, &point)) return 1;
    x = (uint32_t)point.x;
    y = (uint32_t)point.y;
#else
    for (; w; w = r86_window_lookup(w->bridge, w->parent)) {
        x -= (uint32_t)w->x;
        y -= (uint32_t)w->y;
    }
#endif
    r86_put_u32(out, x);
    r86_put_u32(out + 4, y);
    *value = 1;
    return 1;
}

int r86_window_position_target(R86Window *w, uint32_t after, uint32_t flags, uintptr_t *target)
{
    enum { NO_ZORDER = 4 };
    R86Window *sibling = NULL;
    if (flags & NO_ZORDER) after = 0;
    if (after > 1 && after < UINT32_C(0xfffffffe)) {
        sibling = r86_window_lookup(w->bridge, after);
        if (!sibling || sibling->parent != w->parent) return 0;
    }
    *target = sibling ? (uintptr_t)sibling->host.window : (uintptr_t)(intptr_t)(int32_t)after;
    return 1;
}

uint32_t r86_window_position(R86Window *w, const uint32_t *a)
{
    uintptr_t target;
    uint32_t flags = a[6];
    if (!r86_window_position_target(w, a[1], flags, &target)) return 0;
#ifdef _WIN32
    return SetWindowPos(w->host.window, (HWND)target, (int32_t)a[2], (int32_t)a[3],
                        (int32_t)a[4], (int32_t)a[5], flags) != 0;
#else
    enum { NO_SIZE = 1, NO_MOVE = 2, SHOW_WINDOW = 0x40, HIDE_WINDOW = 0x80 };
    if (!(flags & NO_MOVE)) { w->x = (int32_t)a[2]; w->y = (int32_t)a[3]; }
    if (!(flags & NO_SIZE)) { w->width = (int32_t)a[4]; w->height = (int32_t)a[5]; }
    if (flags & (SHOW_WINDOW | HIDE_WINDOW)) w->visible = (flags & SHOW_WINDOW) != 0;
    return 1;
#endif
}

static uint32_t command(R86Window *w, unsigned op, const uint32_t *a)
{
    switch (op) {
    case POSITION: return r86_window_position(w, a);
#ifdef _WIN32
    case MOVE: return MoveWindow(w->host.window, (int32_t)a[1], (int32_t)a[2],
                                 (int32_t)a[3], (int32_t)a[4], a[5] != 0) != 0;
    case SHOW: return ShowWindow(w->host.window, (int32_t)a[1]) != 0;
    case VISIBLE: return IsWindowVisible(w->host.window) != 0;
    case UPDATE: return UpdateWindow(w->host.window) != 0;
    case ZOOMED: return IsZoomed(w->host.window) != 0;
    case ICONIC: return IsIconic(w->host.window) != 0;
#else
    case MOVE: return r86_window_position(w, (uint32_t[]){a[0], 0, a[1], a[2], a[3], a[4], 4});
    case SHOW: {
        int previous = w->visible;
        w->visible = a[1] != 0;
        return (uint32_t)previous;
    }
    case VISIBLE:
        for (; w; w = r86_window_lookup(w->bridge, w->parent))
            if (!w->visible) return 0;
        return 1;
    case UPDATE: return 1;
#endif
    default: return 0;
    }
}

static int scroll(R86Window *w, unsigned op, const uint32_t *a, uint32_t *value)
{
    enum { RANGE = 1, PAGE = 2, POS = 4, TRACK = 16, BYTES = 28 };
    if (a[1] > 1) return 1; /* Horizontal and vertical window scroll bars. */
    R86Process *p = w->bridge->process;
    uint8_t *data = r86_process_span(p, a[2], BYTES, op == GET_SCROLL);
    if (!data) return fault(value, a[2]);
    if (pe_u32(data) != BYTES) return 1;
    const uint32_t mask = pe_u32(data + 4);
#ifdef _WIN32
    SCROLLINFO info = {sizeof info, mask, (int32_t)pe_u32(data + 8), (int32_t)pe_u32(data + 12),
                       pe_u32(data + 16), (int32_t)pe_u32(data + 20), (int32_t)pe_u32(data + 24)};
    if (op == SET_SCROLL) {
        *value = (uint32_t)SetScrollInfo(w->host.window, (int)a[1], &info, a[3] != 0);
        return 1;
    }
    if (!GetScrollInfo(w->host.window, (int)a[1], &info)) return 1;
    const uint32_t fields[] = {(uint32_t)info.nMin, (uint32_t)info.nMax, info.nPage,
                               (uint32_t)info.nPos, (uint32_t)info.nTrackPos};
#else
    uint32_t *fields = w->scroll[a[1]];
    if (op == SET_SCROLL) {
        if (mask & RANGE) { fields[0] = pe_u32(data + 8); fields[1] = pe_u32(data + 12); }
        if (mask & PAGE) fields[2] = pe_u32(data + 16);
        if (mask & POS) fields[3] = pe_u32(data + 20);
        int64_t min = (int32_t)fields[0], max = (int32_t)fields[1];
        if (max < min) max = min;
        uint64_t range = (uint64_t)(max - min + 1);
        if (fields[2] > range) fields[2] = (uint32_t)range;
        max -= fields[2] ? fields[2] - 1 : 0;
        int64_t pos = (int32_t)fields[3];
        fields[3] = (uint32_t)(pos < min ? min : pos > max ? max : pos);
        *value = fields[3];
        return 1;
    }
#endif
    const uint32_t field_masks[] = {RANGE, RANGE, PAGE, POS, TRACK};
    for (unsigned i = 0; i < 5; ++i)
        if (mask & field_masks[i]) r86_put_u32(data + 8 + i * 4, fields[i]);
    *value = 1;
    return 1;
}

static uint32_t show_scrollbar(R86Window *w, uint32_t bar, int show)
{
    enum { HORZ = 0, VERT = 1, BOTH = 3, H_STYLE = 0x00100000, V_STYLE = 0x00200000 };
    if (bar != HORZ && bar != VERT && bar != BOTH) return 0;
    uint32_t change = bar == BOTH ? H_STYLE | V_STYLE : bar == HORZ ? H_STYLE : V_STYLE;
#ifdef _WIN32
    if (!ShowScrollBar(w->host.window, (int)bar, show)) return 0;
    /* Keep the guest GWL_STYLE view in step with the actual window. */
    uint32_t native_style = (uint32_t)GetWindowLongW(w->host.window, GWL_STYLE);
    w->style = (w->style & ~change) | (native_style & change);
#else
    w->style = (w->style & ~change) | (show ? change : 0);
#endif
    return 1;
}

static uint32_t scroll_position(const R86Window *w, uint32_t bar)
{
    if (bar > 1) return 0;
#ifdef _WIN32
    return (uint32_t)GetScrollPos(w->host.window, (int)bar);
#else
    return w->scroll[bar][3];
#endif
}

static int placement(R86Window *w, uint32_t va, uint32_t *value)
{
    enum { BYTES = 44 };
    uint8_t *out = r86_process_span(w->bridge->process, va, BYTES, 1);
    if (!out) return fault(value, va);
    if (pe_u32(out) != BYTES) return 1;
#ifdef _WIN32
    WINDOWPLACEMENT info = {.length = sizeof info};
    if (!GetWindowPlacement(w->host.window, &info)) return 1;
    const uint32_t fields[] = {BYTES, info.flags, info.showCmd, (uint32_t)info.ptMinPosition.x,
        (uint32_t)info.ptMinPosition.y, (uint32_t)info.ptMaxPosition.x, (uint32_t)info.ptMaxPosition.y,
        (uint32_t)info.rcNormalPosition.left, (uint32_t)info.rcNormalPosition.top,
        (uint32_t)info.rcNormalPosition.right, (uint32_t)info.rcNormalPosition.bottom};
#else
    uint32_t x = (uint32_t)w->x, y = (uint32_t)w->y;
    const uint32_t fields[] = {BYTES, 0, w->visible ? 1u : 0, UINT32_MAX, UINT32_MAX,
        UINT32_MAX, UINT32_MAX, x, y, x + (uint32_t)w->width, y + (uint32_t)w->height};
#endif
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i) r86_put_u32(out + i*4, fields[i]);
    *value = 1;
    return 1;
}

static int scroll_window(R86Window *w, const uint32_t *a, uint32_t *value)
{
#ifdef _WIN32
    RECT rects[2];
#endif
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t va = a[3 + i];
        if (!va) continue;
        const uint8_t *data = r86_process_span(w->bridge->process, va, 16, 0);
        if (!data) return fault(value, va);
#ifdef _WIN32
        rects[i] = (RECT){(int32_t)pe_u32(data), (int32_t)pe_u32(data+4),
                          (int32_t)pe_u32(data+8), (int32_t)pe_u32(data+12)};
#endif
    }
#ifdef _WIN32
    *value = ScrollWindow(w->host.window, (int32_t)a[1], (int32_t)a[2],
                          a[3] ? &rects[0] : NULL, a[4] ? &rects[1] : NULL) != 0;
#else
    *value = 1; /* No pixel surface in the headless backend. */
#endif
    return 1;
}

int r86_window_geometry(R86WindowBridge *b, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    if (!b->process) return 0;
    unsigned op = 0;
    while (op < sizeof geometry / sizeof geometry[0] && strcmp(name, geometry[op].name)) ++op;
    if (op == sizeof geometry / sizeof geometry[0]) return 0;
    unsigned words = geometry[op].words;
    const uint8_t *args = r86_process_span(b->process, args_va, words * 4, 0);
    if (*argc < words || !args) return fault(value, args_va);
    *argc = words;
    *value = 0;
    R86Window *w = r86_window_lookup(b, pe_u32(args));
    if (!w) return 1;
    uint32_t a[7];
    for (unsigned i = 0; i < words; ++i) a[i] = pe_u32(args + i * 4);
    if (op == CLIENT_RECT || op == WINDOW_RECT) return rectangle(w, op == CLIENT_RECT, a[1], value);
    if (op == SCREEN_TO_CLIENT) return screen_to_client(w, a[1], value);
    if (op == INVALIDATE) return invalidate(w, a, value);
    if (op == TITLE) return r86_window_write_text(w, a[1], value);
    if (op == READ_TITLE) return r86_window_read_text(w, a[1], a[2], value);
    if (op == TITLE_LENGTH) { *value = r86_window_text_length(w); return 1; }
    if (op == PLACEMENT) return placement(w, a[1], value);
    if (op == SCROLL_WINDOW) return scroll_window(w, a, value);
    if (op == GET_SCROLL || op == SET_SCROLL) return scroll(w, op, a, value);
    if (op == SHOW_SCROLL) { *value = show_scrollbar(w, a[1], a[2] != 0); return 1; }
    if (op == SCROLL_POS) { *value = scroll_position(w, a[1]); return 1; }
    *value = command(w, op, a);
    return 1;
}
