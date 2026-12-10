#include "window_internal.h"

#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static R86Window *child_by_id(R86Window *parent, uint32_t id)
{
    R86Window *windows = parent->bridge->objects->windows;
    for (unsigned i = 0; i < R86_WINDOWS; ++i) {
        R86Window *w = windows + i;
        if (w->parent == parent->hwnd && id == w->id && r86_window_host_live(&w->host)) return w;
    }
    return NULL;
}

uint32_t r86_window_text_length(R86Window *w)
{
#ifdef _WIN32
    return (uint32_t)GetWindowTextLengthW(w->host.window);
#else
    uint32_t n = 0;
    while (w->control_title[n]) ++n;
    return n;
#endif
}

int r86_window_read_text(R86Window *w, uint32_t va, uint32_t units, uint32_t *value)
{
    if (!units || units > INT32_MAX) return 1;
    uint16_t text[1024] = {0};
    size_t cap = units < 1024 ? units : 1024;
#ifdef _WIN32
    size_t n = (size_t)GetWindowTextW(w->host.window, (WCHAR *)text, (int)cap);
#else
    size_t n = 0;
    while (n + 1 < cap && w->control_title[n]) {
        text[n] = w->control_title[n];
        ++n;
    }
#endif
    uint8_t *out = r86_process_span(w->bridge->process, va, (n + 1) * 2, 1);
    if (!out) { *value = va; return -1; }
    for (size_t i = 0; i <= n; ++i) {
        out[2 * i] = (uint8_t)text[i];
        out[2 * i + 1] = (uint8_t)(text[i] >> 8);
    }
    *value = (uint32_t)n;
    return 1;
}

static int publish_text(R86Window *w, const uint16_t *text, uint32_t *value)
{
#ifdef _WIN32
    *value = SetWindowTextW(w->host.window, (const WCHAR *)text) != 0;
#else
    size_t n = 0;
    while (text[n]) ++n;
    memcpy(w->control_title, text, (n + 1) * sizeof *text);
    w->selection_start = w->selection_end = 0;
    w->edit_modified = 0;
    *value = 1;
#endif
    return 1;
}

int r86_window_write_text(R86Window *w, uint32_t va, uint32_t *value)
{
    uint16_t text[1024] = {0};
    if (va) {
        int read = r86_window_text(w->bridge, va, text, sizeof text / sizeof *text, value);
        if (read != 1) return read < 0 ? -1 : 1;
    }
    return publish_text(w, text, value);
}

static int set_integer(R86Window *w, const uint32_t *a, uint32_t *value)
{
    char digits[16];
    uint16_t text[16] = {0};
    int n = a[3] ? snprintf(digits, sizeof digits, "%d", (int32_t)a[2])
                 : snprintf(digits, sizeof digits, "%u", a[2]);
    if (n < 0 || n >= (int)sizeof digits) return 1;
    for (int i = 0; i < n; ++i) text[i] = (uint8_t)digits[i];
    return publish_text(w, text, value);
}

int r86_window_dialog_item(R86Window *parent, const char *name, const uint32_t *a, uint32_t *value)
{
    R86Window *w = child_by_id(parent, a[1]);
    if (!w) return 1;
    if (!strcmp(name, "GetDlgItem")) { *value = w->hwnd; return 1; }
    if (!w->host.control) return 0;
    if (!strcmp(name, "GetDlgItemTextW")) return r86_window_read_text(w, a[2], a[3], value);
    if (!strcmp(name, "SetDlgItemInt")) return set_integer(w, a, value);
    return r86_window_write_text(w, a[2], value);
}
