/* The native toolbar takes a different pointer-sized TBBUTTONINFO layout.
 * Only validated and copied strings ever cross the guest/host boundary. */
#include "window_toolbar.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
_Static_assert(sizeof(TBBUTTONINFOW) == (sizeof(void *) == 8 ? 48 : 32), "native TBBUTTONINFO layout");
#endif

enum { IMAGE = 1, TEXT = 2, STATE = 4, STYLE = 8, DATA = 16, COMMAND = 32, WIDTH = 64,
       INFO_BYTES = 32, TEXT_UNITS = 1024 };
#define BY_INDEX UINT32_C(0x80000000)

typedef struct {
    uint32_t mask, command, image, data, va, units;
    uint8_t state, style;
    uint16_t width;
    uint16_t *label;
} ButtonInfo;

static int fault(uint32_t *value, uint32_t va)
{
    *value = va;
    return -1;
}

static size_t text_size(const uint16_t *str)
{
    size_t n = 0;
    while (str && str[n]) ++n;
    return n;
}

int r86_toolbar_copy_text(R86Window *w, uint32_t va, uint16_t **out, uint32_t *value)
{
    uint16_t text[TEXT_UNITS];
    int status = r86_window_text(w->bridge, va, text, TEXT_UNITS, value);
    if (status != 1) return status;
    size_t bytes = (text_size(text) + 1) * sizeof *text;
    *out = malloc(bytes);
    if (!*out) return 0;
    memcpy(*out, text, bytes);
    return 1;
}

static void write_text(uint8_t *out, const uint16_t *text, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        out[2*i] = (uint8_t)text[i];
        out[2*i+1] = (uint8_t)(text[i] >> 8);
    }
    out[2*n] = out[2*n+1] = 0;
}

#ifndef _WIN32
int r86_toolbar_find(const R86Window *w, uint32_t key, bool by_index)
{
    if (by_index) return key < w->buttons ? (int)key : -1;
    for (unsigned i = 0; i < w->buttons; ++i)
        if (w->toolbar[i][1] == key) return (int)i;
    return -1;
}

uint16_t r86_toolbar_width(const R86Window *w, unsigned index)
{
    if (w->toolbar_widths[index]) return w->toolbar_widths[index];
    uint32_t width = w->toolbar[index][0];
    if ((w->toolbar[index][2] & 0x100) && width && width <= UINT16_MAX) return (uint16_t)width;
    return 24;
}
#endif

int r86_toolbar_button_text(R86Window *w, const uint32_t *a, uint32_t *value)
{
    *value = UINT32_MAX;
#ifdef _WIN32
    LRESULT length = SendMessageW(w->host.window, TB_GETBUTTONTEXTW, a[2], 0);
    if (length < 0 || length >= TEXT_UNITS) return 1;
    uint16_t native[TEXT_UNITS];
    const uint16_t *text = native;
#else
    int i = r86_toolbar_find(w, a[2], false);
    const uint16_t *text = i < 0 ? NULL : w->toolbar_labels[i];
    if (!text) return 1;
    size_t length = text_size(text);
#endif
    if (a[3]) {
        uint8_t *dest = r86_process_span(w->bridge->process, a[3], ((size_t)length + 1) * 2, 1);
        if (!dest) return fault(value, a[3]);
#ifdef _WIN32
        if (SendMessageW(w->host.window, TB_GETBUTTONTEXTW, a[2], (LPARAM)native) != length) return 1;
#endif
        write_text(dest, text, (size_t)length);
    }
    *value = (uint32_t)length;
    return 1;
}

static int set_button(R86Window *w, uint32_t key, ButtonInfo *b)
{
#ifdef _WIN32
    TBBUTTONINFOW info = {.cbSize = sizeof info, .dwMask = b->mask, .idCommand = (int)b->command,
        .iImage = (int)b->image, .fsState = b->state, .fsStyle = b->style, .cx = b->width,
        .lParam = b->data, .pszText = (WCHAR *)b->label};
    return SendMessageW(w->host.window, TB_SETBUTTONINFOW, key, (LPARAM)&info) != 0;
#else
    int i = r86_toolbar_find(w, key, (b->mask & BY_INDEX) != 0);
    if (i < 0) return 0;
    uint32_t *row = w->toolbar[i];
    if (b->mask & COMMAND) row[1] = b->command;
    if (b->mask & IMAGE) row[0] = b->image;
    if (b->mask & STATE) row[2] = (row[2] & ~0xffu) | b->state;
    if (b->mask & STYLE) row[2] = (row[2] & ~0xff00u) | ((uint32_t)b->style << 8);
    if (b->mask & WIDTH) w->toolbar_widths[i] = b->width;
    if (b->mask & DATA) row[3] = b->data;
    if (b->mask & TEXT) {
        free(w->toolbar_labels[i]);
        w->toolbar_labels[i] = b->label;
        row[4] = UINT32_MAX;
        b->label = NULL;
    }
    return 1;
#endif
}

static int get_button(R86Window *w, uint32_t key, ButtonInfo *b, uint16_t *dest)
{
#ifdef _WIN32
    TBBUTTONINFOW info = {.cbSize = sizeof info, .dwMask = b->mask & ~(b->units ? 0u : TEXT),
        .pszText = (WCHAR *)dest, .cchText = (int)b->units};
    LRESULT index = SendMessageW(w->host.window, TB_GETBUTTONINFOW, key, (LPARAM)&info);
    if (index < 0) return -1;
    b->command = (uint32_t)info.idCommand;
    b->image = (uint32_t)info.iImage;
    b->state = info.fsState;
    b->style = info.fsStyle;
    b->width = info.cx;
    b->data = (uint32_t)info.lParam;
    return (int)index;
#else
    int i = r86_toolbar_find(w, key, (b->mask & BY_INDEX) != 0);
    if (i < 0) return -1;
    const uint32_t *row = w->toolbar[i];
    b->command = row[1]; b->image = row[0];
    b->state = (uint8_t)row[2]; b->style = (uint8_t)(row[2] >> 8);
    b->width = r86_toolbar_width(w, (unsigned)i); b->data = row[3];
    if (b->units) {
        const uint16_t *text = w->toolbar_labels[i];
        size_t length = text_size(text);
        if (length >= b->units) length = b->units - 1;
        if (length) memcpy(dest, text, length * sizeof *text);
        dest[length] = 0;
    }
    return i;
#endif
}

static int store_info(R86Window *w, uint32_t key, ButtonInfo *b, uint8_t *raw, uint32_t *value)
{
    uint16_t text[TEXT_UNITS] = {0};
    uint8_t *dest = NULL;
    if ((b->mask & TEXT) && b->va && (int32_t)b->units > 0) {
        if (b->units > TEXT_UNITS) b->units = TEXT_UNITS;
        dest = r86_process_span(w->bridge->process, b->va, b->units * 2, 1);
        if (!dest) return fault(value, b->va);
    } else b->units = 0;
    int result = get_button(w, key, b, text);
    *value = (uint32_t)result;
    if (result < 0) return 1;
    if (dest) {
        text[b->units - 1] = 0;
        write_text(dest, text, text_size(text));
    }
    if (b->mask & COMMAND) r86_put_u32(raw + 8, b->command);
    if (b->mask & IMAGE) r86_put_u32(raw + 12, b->image);
    if (b->mask & STATE) raw[16] = b->state;
    if (b->mask & STYLE) raw[17] = b->style;
    if (b->mask & WIDTH) { raw[18] = (uint8_t)b->width; raw[19] = (uint8_t)(b->width >> 8); }
    if (b->mask & DATA) r86_put_u32(raw + 20, b->data);
    return 1;
}

int r86_toolbar_button_info(R86Window *w, const uint32_t *a, bool set, uint32_t *value)
{
    *value = set ? 0 : UINT32_MAX;
    if (!a[3]) return 1;
    uint8_t *raw = r86_process_span(w->bridge->process, a[3], INFO_BYTES, !set);
    if (!raw) return fault(value, a[3]);
    ButtonInfo b = {.mask = pe_u32(raw + 4), .command = pe_u32(raw + 8),
        .image = pe_u32(raw + 12), .state = raw[16], .style = raw[17], .width = pe_u16(raw + 18),
        .data = pe_u32(raw + 20), .va = pe_u32(raw + 24), .units = pe_u32(raw + 28)};
    if (pe_u32(raw) != INFO_BYTES || (b.mask & ~(BY_INDEX | IMAGE | TEXT | STATE | STYLE | DATA | COMMAND | WIDTH)))
        return 1;
    if (!set) return store_info(w, a[2], &b, raw, value);
    if ((b.mask & TEXT) && b.va) {
        int copied = r86_toolbar_copy_text(w, b.va, &b.label, value);
        if (copied != 1) return copied < 0 ? -1 : 1;
    }
    *value = set_button(w, a[2], &b);
    free(b.label);
    return 1;
}
