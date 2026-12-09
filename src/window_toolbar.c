#include "window_toolbar.h"
#include "window_gdi.h"
#include "pe_bytes.h"

#include <string.h>
#include <stdlib.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
_Static_assert(sizeof(TBBUTTON) == (sizeof(void *) == 8 ? 32 : 20), "native TBBUTTON layout");
#endif

enum {
    ENABLE = 0x401, CHECK = 0x402, HIDE = 0x404, IS_ENABLED = 0x409, IS_CHECKED = 0x40a, IS_HIDDEN = 0x40c,
    SET_STATE = 0x411, GET_STATE = 0x412, ADD_ANSI = 0x414, DELETE_BUTTON = 0x416,
    GET_BUTTON = 0x417, BUTTON_COUNT = 0x418, ITEM_RECT = 0x41d, STRUCT_SIZE = 0x41e,
    COMMAND_INDEX = 0x419, AUTO_SIZE = 0x421, NORMAL_IMAGES = 0x430, GET_NORMAL_IMAGES = 0x431,
    COMMAND_RECT = 0x433, HOT_IMAGES = 0x434, DISABLED_IMAGES = 0x436, GET_INFO = 0x43f,
    SET_INFO = 0x440, ADD_WIDE = 0x444, GET_TEXT = 0x44b, ADD_STRING = 0x44d,
    SET_EXTENDED = 0x454, GET_EXTENDED = 0x455, BUTTON_BYTES = 20
};

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

void r86_window_toolbar_close(R86Window *w)
{
#ifndef _WIN32
    for (unsigned i = 0; i < w->buttons; ++i) {
        free(w->toolbar_labels[i]);
        w->toolbar_labels[i] = NULL;
    }
    w->buttons = 0;
#else
    (void)w;
#endif
}

static int add_buttons(R86Window *w, const uint32_t *a, uint32_t *value)
{
    uint32_t count = a[2], va = a[3];
    if (!count || count > R86_TOOLBAR_BUTTONS) return 1;
    const uint8_t *raw = r86_process_span(w->bridge->process, va, count * BUTTON_BYTES, 0);
    if (!raw) return fault(value, va);
    uint16_t *labels[R86_TOOLBAR_BUTTONS] = {0};
#ifdef _WIN32
    TBBUTTON buttons[R86_TOOLBAR_BUTTONS] = {0};
#else
    if (count > R86_TOOLBAR_BUTTONS - w->buttons) return 1;
#endif
    int status = 1;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *record = raw + i * BUTTON_BYTES;
        uint32_t label = pe_u32(record + 16);
        if (label > UINT16_MAX && label != UINT32_MAX) {
            status = a[1] == ADD_WIDE ? r86_window_dup_text(w->bridge, label, &labels[i], value) : 0;
            if (status != 1) break;
        }
#ifdef _WIN32
        buttons[i].iBitmap = (int32_t)pe_u32(record);
        buttons[i].idCommand = (int32_t)pe_u32(record + 4);
        buttons[i].fsState = record[8];
        buttons[i].fsStyle = record[9];
        buttons[i].dwData = pe_u32(record + 12);
        buttons[i].iString = labels[i] ? (INT_PTR)labels[i] : (int32_t)label;
#endif
    }
    if (status == 1) {
#ifdef _WIN32
        *value = SendMessageW(w->host.window, TB_ADDBUTTONSW, count, (LPARAM)buttons) != 0;
#else
        for (unsigned i = 0; i < count; ++i) {
            unsigned index = w->buttons++;
            for (unsigned j = 0; j < 5; ++j)
                w->toolbar[index][j] = pe_u32(raw + i * BUTTON_BYTES + j * 4);
            w->toolbar_widths[index] = 0;
            w->toolbar_labels[index] = labels[i];
            if (labels[i]) w->toolbar[index][4] = UINT32_MAX;
            labels[i] = NULL;
        }
        *value = 1;
#endif
    }
    for (unsigned i = 0; i < count; ++i) free(labels[i]);
    return status < 0 ? -1 : 1;
}

static int read_button(R86Window *w, const uint32_t *a, uint32_t *value)
{
    uint8_t *out = r86_process_span(w->bridge->process, a[3], BUTTON_BYTES, 1);
    if (!out) return fault(value, a[3]);
#ifdef _WIN32
    TBBUTTON button = {0};
    if (!SendMessageW(w->host.window, TB_GETBUTTON, a[2], (LPARAM)&button)) return 1;
    uint32_t fields[] = {(uint32_t)button.iBitmap, (uint32_t)button.idCommand,
                         button.fsState | ((uint32_t)button.fsStyle << 8), (uint32_t)button.dwData,
                         button.iString >= -1 && button.iString <= UINT16_MAX ? (uint32_t)button.iString : UINT32_MAX};
#else
    if (a[2] >= w->buttons) return 1;
    const uint32_t *fields = w->toolbar[a[2]];
#endif
    for (unsigned i = 0; i < 5; ++i) r86_put_u32(out + 4 * i, fields[i]);
    *value = 1;
    return 1;
}

static int button_rect(R86Window *w, const uint32_t *a, uint32_t *value)
{
    uint8_t *out = r86_process_span(w->bridge->process, a[3], 16, 1);
    if (!out) return fault(value, a[3]);
#ifdef _WIN32
    RECT native;
    if (!SendMessageW(w->host.window, a[1], a[2], (LPARAM)&native)) return 1;
    int32_t rect[] = {native.left, native.top, native.right, native.bottom};
#else
    int index = r86_toolbar_find(w, a[2], a[1] == ITEM_RECT);
    if (index < 0 || (w->toolbar[index][2] & 8)) return 1;
    int32_t left = 0;
    for (int i = 0; i < index; ++i)
        if (!(w->toolbar[i][2] & 8)) left += r86_toolbar_width(w, (unsigned)i);
    int32_t rect[] = {left, 0, left + r86_toolbar_width(w, (unsigned)index), 24};
#endif
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(out + 4 * i, (uint32_t)rect[i]);
    *value = 1;
    return 1;
}

static int image_list(R86Window *w, unsigned slot, const uint32_t *a, uint32_t *value)
{
    if (a[2]) return 0; /* The supported messages address the default list. */
    uintptr_t native;
    if (!r86_gdi_image_handle(w->bridge->gdi, a[3], &native)) return 1;
#ifdef _WIN32
    SendMessageW(w->host.window, a[1], 0, (LPARAM)native);
#endif
    *value = w->control_images[slot];
    w->control_images[slot] = a[3];
    return 1;
}

static int add_string(R86Window *w, const uint32_t *a, uint32_t *value)
{
    *value = UINT32_MAX;
    if (a[2] || !a[3]) return 1;
    uint16_t text[1025] = {0};
    int read = r86_window_text(w->bridge, a[3], text, 1024, value);
    if (read != 1) return read < 0 ? -1 : 1;
#ifdef _WIN32
    *value = (uint32_t)SendMessageW(w->host.window, TB_ADDSTRINGW, 0, (LPARAM)text);
#else
    *value = w->strings++;
#endif
    return 1;
}

#ifndef _WIN32
static void delete_button(R86Window *w, unsigned index)
{
    free(w->toolbar_labels[index]);
    unsigned after = --w->buttons - index;
    if (after) {
        memmove(w->toolbar[index], w->toolbar[index + 1], after * sizeof w->toolbar[0]);
        memmove(w->toolbar_labels + index, w->toolbar_labels + index + 1, after * sizeof w->toolbar_labels[0]);
        memmove(w->toolbar_widths + index, w->toolbar_widths + index + 1, after * sizeof w->toolbar_widths[0]);
    }
    w->toolbar_labels[w->buttons] = NULL;
}

static uint32_t button_state(R86Window *w, const uint32_t *a)
{
    int index = r86_toolbar_find(w, a[2], false);
    if (a[1] == COMMAND_INDEX) return (uint32_t)index;
    if (index < 0) return a[1] == GET_STATE ? UINT32_MAX : 0;
    uint32_t *packed = &w->toolbar[index][2];
    if (a[1] == GET_STATE) return *packed & 0xff;
    if (a[1] == SET_STATE) { *packed = (*packed & ~0xffu) | (a[3] & 0xffu); return 1; }
    uint32_t mask = a[1] == ENABLE || a[1] == IS_ENABLED ? 4 : a[1] == CHECK || a[1] == IS_CHECKED ? 1 : 8;
    if (a[1] == IS_ENABLED || a[1] == IS_CHECKED || a[1] == IS_HIDDEN) return (*packed & mask) != 0;
    *packed = (*packed & ~mask) | ((a[3] & 0xffff) ? mask : 0);
    return 1;
}
#endif

static int scalar(R86Window *w, const uint32_t *a, uint32_t *value)
{
    switch (a[1]) {
    case BUTTON_COUNT: case DELETE_BUTTON: case ENABLE: case CHECK: case AUTO_SIZE:
    case SET_EXTENDED: case GET_EXTENDED: case HIDE: case IS_ENABLED: case IS_CHECKED: case IS_HIDDEN:
    case SET_STATE: case GET_STATE: case COMMAND_INDEX:
        break;
    default: return 0;
    }
#ifdef _WIN32
    *value = (uint32_t)SendMessageW(w->host.window, a[1], a[2], (LPARAM)(int32_t)a[3]);
#else
    switch (a[1]) {
    case BUTTON_COUNT: *value = w->buttons; break;
    case DELETE_BUTTON:
        if (a[2] < w->buttons) {
            delete_button(w, a[2]);
            *value = 1;
        }
        break;
    case GET_EXTENDED: *value = w->extended_style; break;
    case SET_EXTENDED: {
        uint32_t mask = a[2] ? a[2] : UINT32_MAX;
        *value = w->extended_style;
        w->extended_style = (w->extended_style & ~mask) | (a[3] & mask);
        break;
    }
    case AUTO_SIZE: break;
    default: *value = button_state(w, a); break;
    }
#endif
    return 1;
}

int r86_window_toolbar(R86Window *w, const uint32_t *a, uint32_t *value)
{
    switch (a[1]) {
    case STRUCT_SIZE:
        if (a[2] != BUTTON_BYTES || a[3]) return 0;
#ifdef _WIN32
        SendMessageW(w->host.window, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
#endif
        return 1;
    case ADD_WIDE: case ADD_ANSI: return add_buttons(w, a, value);
    case GET_BUTTON: return read_button(w, a, value);
    case ITEM_RECT: case COMMAND_RECT: return button_rect(w, a, value);
    case GET_INFO: case SET_INFO: return r86_toolbar_button_info(w, a, a[1] == SET_INFO, value);
    case GET_TEXT: return r86_toolbar_button_text(w, a, value);
    case ADD_STRING: return add_string(w, a, value);
    case NORMAL_IMAGES: return image_list(w, 0, a, value);
    case HOT_IMAGES: return image_list(w, 1, a, value);
    case DISABLED_IMAGES: return image_list(w, 2, a, value);
    case GET_NORMAL_IMAGES: *value = a[2] ? 0 : w->control_images[0]; return 1;
    default: return scalar(w, a, value);
    }
}
