#include "window_internal.h"
#include "window_gdi.h"
#include "pe_bytes.h"

#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
_Static_assert(sizeof(TBBUTTON) == (sizeof(void *) == 8 ? 32 : 20), "native TBBUTTON layout");
#endif

enum {
    ENABLE = 0x401, CHECK = 0x402, ADD_ANSI = 0x414, DELETE_BUTTON = 0x416,
    GET_BUTTON = 0x417, BUTTON_COUNT = 0x418, ITEM_RECT = 0x41d, STRUCT_SIZE = 0x41e,
    AUTO_SIZE = 0x421, NORMAL_IMAGES = 0x430, GET_NORMAL_IMAGES = 0x431, HOT_IMAGES = 0x434,
    DISABLED_IMAGES = 0x436, ADD_WIDE = 0x444, ADD_STRING = 0x44d, SET_EXTENDED = 0x454,
    GET_EXTENDED = 0x455, BUTTON_BYTES = 20, BUTTON_LIMIT = 64
};

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static int add_buttons(R86Window *w, uint32_t count, uint32_t va, uint32_t *value)
{
    if (!count || count > BUTTON_LIMIT) return 1;
    const uint8_t *raw = r86_process_span(w->bridge->process, va, count * BUTTON_BYTES, 0);
    if (!raw) return fault(value, va);
#ifdef _WIN32
    TBBUTTON buttons[BUTTON_LIMIT] = {0};
#else
    if (count > BUTTON_LIMIT - w->buttons) return 1;
#endif
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *record = raw + i * BUTTON_BYTES;
        uint32_t label = pe_u32(record + 16);
        if (label > UINT16_MAX && label != UINT32_MAX) return 0;
#ifdef _WIN32
        buttons[i].iBitmap = (int32_t)pe_u32(record);
        buttons[i].idCommand = (int32_t)pe_u32(record + 4);
        buttons[i].fsState = record[8];
        buttons[i].fsStyle = record[9];
        buttons[i].dwData = pe_u32(record + 12);
        buttons[i].iString = (int32_t)label;
#endif
    }
#ifdef _WIN32
    *value = SendMessageW(w->host.window, TB_ADDBUTTONSW, count, (LPARAM)buttons) != 0;
#else
    for (unsigned i = 0; i < count; ++i)
        for (unsigned j = 0; j < 5; ++j)
            w->toolbar[w->buttons + i][j] = pe_u32(raw + i * BUTTON_BYTES + j * 4);
    w->buttons += count;
    *value = 1;
#endif
    return 1;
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
    if (!SendMessageW(w->host.window, TB_GETITEMRECT, a[2], (LPARAM)&native)) return 1;
    int32_t rect[] = {native.left, native.top, native.right, native.bottom};
#else
    if (a[2] >= w->buttons) return 1;
    int32_t rect[] = {(int32_t)a[2] * 24, 0, ((int32_t)a[2] + 1) * 24, 24};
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

static int scalar(R86Window *w, const uint32_t *a, uint32_t *value)
{
    switch (a[1]) {
    case BUTTON_COUNT: case DELETE_BUTTON: case ENABLE: case CHECK: case AUTO_SIZE:
    case SET_EXTENDED: case GET_EXTENDED:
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
            --w->buttons;
            if (a[2] < w->buttons)
                memmove(w->toolbar[a[2]], w->toolbar[a[2] + 1],
                        (w->buttons - a[2]) * sizeof w->toolbar[0]);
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
    case ENABLE: case CHECK:
        for (unsigned i = 0; i < w->buttons; ++i)
            if (w->toolbar[i][1] == a[2]) { *value = 1; break; }
        break;
    default: break;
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
    case ADD_WIDE: case ADD_ANSI: return add_buttons(w, a[2], a[3], value);
    case GET_BUTTON: return read_button(w, a, value);
    case ITEM_RECT: return button_rect(w, a, value);
    case ADD_STRING: return add_string(w, a, value);
    case NORMAL_IMAGES: return image_list(w, 0, a, value);
    case HOT_IMAGES: return image_list(w, 1, a, value);
    case DISABLED_IMAGES: return image_list(w, 2, a, value);
    case GET_NORMAL_IMAGES: *value = a[2] ? 0 : w->control_images[0]; return 1;
    default: return scalar(w, a, value);
    }
}
