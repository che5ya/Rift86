/* Translate selection, formatting and modification state for edit controls. */
#include "window_internal.h"
#include "pe_bytes.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { GET_SELECTION = 0xb0, SET_SELECTION = 0xb1, GET_FORMAT_RECT = 0xb2,
       GET_MODIFY = 0xb8, SET_MODIFY = 0xb9 };

static int fault(uint32_t *value, uint32_t va)
{
    *value = va;
    return -1;
}

static int get_selection(R86Window *w, const uint32_t *a, uint32_t *value)
{
    R86Process *p = w->bridge->process;
    uint8_t *start = a[2] ? r86_process_span(p, a[2], 4, 1) : NULL;
    uint8_t *end = a[3] ? r86_process_span(p, a[3], 4, 1) : NULL;
    if (a[2] && !start) return fault(value, a[2]);
    if (a[3] && !end) return fault(value, a[3]);
#ifdef _WIN32
    DWORD first = 0, last = 0;
    *value = (uint32_t)SendMessageW(w->host.window, EM_GETSEL, (WPARAM)&first, (LPARAM)&last);
#else
    uint32_t first = w->selection_start, last = w->selection_end;
    *value = first | (last << 16);
#endif
    if (start) r86_put_u32(start, first);
    if (end) r86_put_u32(end, last);
    return 1;
}

static void set_selection(R86Window *w, uint32_t first, uint32_t last)
{
#ifdef _WIN32
    SendMessageW(w->host.window, EM_SETSEL, (WPARAM)(intptr_t)(int32_t)first, (LPARAM)(int32_t)last);
#else
    uint32_t length = r86_window_text_length(w);
    if (first == UINT32_MAX) {
        w->selection_start = w->selection_end;
        return;
    }
    if (first > length) first = length;
    if (last > length) last = length;
    w->selection_start = first < last ? first : last;
    w->selection_end = first < last ? last : first;
#endif
}

static int format_rect(R86Window *w, uint32_t va, uint32_t *value)
{
    uint8_t *out = r86_process_span(w->bridge->process, va, 16, 1);
    if (!out) return fault(value, va);
#ifdef _WIN32
    RECT rect = {0};
    SendMessageW(w->host.window, EM_GETRECT, 0, (LPARAM)&rect);
    const int32_t fields[] = {rect.left, rect.top, rect.right, rect.bottom};
#else
    const int32_t fields[] = {0, 0, w->width, w->height};
#endif
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(out + i*4, (uint32_t)fields[i]);
    return 1;
}

int r86_window_edit(R86Window *w, const uint32_t *a, uint32_t *value)
{
    switch (a[1]) {
    case GET_SELECTION: return get_selection(w, a, value);
    case SET_SELECTION: set_selection(w, a[2], a[3]); return 1;
    case GET_FORMAT_RECT: return format_rect(w, a[3], value);
    case GET_MODIFY:
#ifdef _WIN32
        *value = SendMessageW(w->host.window, EM_GETMODIFY, 0, 0) != 0;
#else
        *value = w->edit_modified;
#endif
        return 1;
    case SET_MODIFY:
#ifdef _WIN32
        SendMessageW(w->host.window, EM_SETMODIFY, a[2] != 0, 0);
#else
        w->edit_modified = a[2] != 0;
#endif
        return 1;
    default: return 0;
    }
}
