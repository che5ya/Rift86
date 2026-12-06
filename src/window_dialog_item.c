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

static int read_item(R86Window *w, const uint32_t *a, uint32_t *value)
{
    if (!a[3] || a[3] > INT32_MAX) return 1;
    uint16_t text[1024] = {0};
    size_t cap = a[3] < 1024 ? a[3] : 1024;
#ifdef _WIN32
    size_t n = (size_t)GetWindowTextW(w->host.window, (WCHAR *)text, (int)cap);
#else
    size_t n = 0;
    while (n + 1 < cap && w->control_title[n]) {
        text[n] = w->control_title[n];
        ++n;
    }
#endif
    uint8_t *out = r86_process_span(w->bridge->process, a[2], (n + 1) * 2, 1);
    if (!out) { *value = a[2]; return -1; }
    for (size_t i = 0; i <= n; ++i) {
        out[2 * i] = (uint8_t)text[i];
        out[2 * i + 1] = (uint8_t)(text[i] >> 8);
    }
    *value = (uint32_t)n;
    return 1;
}

static int set_item(R86Window *w, int integer, const uint32_t *a, uint32_t *value)
{
    uint16_t text[1024] = {0};
    if (integer) {
        char digits[16];
        int n = a[3] ? snprintf(digits, sizeof digits, "%d", (int32_t)a[2])
                     : snprintf(digits, sizeof digits, "%u", a[2]);
        if (n < 0 || n >= (int)sizeof digits) return 1;
        for (int i = 0; i < n; ++i) text[i] = (uint8_t)digits[i];
    } else if (a[2]) {
        int read = r86_window_text(w->bridge, a[2], text, sizeof text / sizeof text[0], value);
        if (read != 1) return read < 0 ? -1 : 1;
    }
#ifdef _WIN32
    *value = SetWindowTextW(w->host.window, (const WCHAR *)text) != 0;
#else
    memcpy(w->control_title, text, sizeof text);
    *value = 1;
#endif
    return 1;
}

int r86_window_dialog_item(R86Window *parent, const char *name, const uint32_t *a, uint32_t *value)
{
    R86Window *w = child_by_id(parent, a[1]);
    if (!w) return 1;
    if (!strcmp(name, "GetDlgItem")) { *value = w->hwnd; return 1; }
    if (!w->host.control) return 0;
    if (!strcmp(name, "GetDlgItemTextW")) return read_item(w, a, value);
    return set_item(w, !strcmp(name, "SetDlgItemInt"), a, value);
}
