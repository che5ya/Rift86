#include "window_modal_internal.h"
#include "pe_bytes.h"

#include <string.h>

#ifdef _WIN32
#include <wchar.h>

enum {
    DLG_ITEM, SEND_ITEM, SET_ITEM_TEXT, READ_ITEM_TEXT, CHECK, IS_CHECKED, END,
    SEND, SET_TEXT, READ_TEXT, TEXT_LENGTH, SET_LONG, GET_LONG, ENABLE, FOCUS,
    WINDOW, PARENT, RECTANGLE, MOVE, POSITION, SHOW, MAP
};
static const struct { const char *name; unsigned words; } apis[] = {
    [DLG_ITEM]={"GetDlgItem",2}, [SEND_ITEM]={"SendDlgItemMessageW",5},
    [SET_ITEM_TEXT]={"SetDlgItemTextW",3}, [READ_ITEM_TEXT]={"GetDlgItemTextW",4},
    [CHECK]={"CheckDlgButton",3}, [IS_CHECKED]={"IsDlgButtonChecked",2}, [END]={"EndDialog",2},
    [SEND]={"SendMessageW",4}, [SET_TEXT]={"SetWindowTextW",2}, [READ_TEXT]={"GetWindowTextW",3},
    [TEXT_LENGTH]={"GetWindowTextLengthW",1}, [SET_LONG]={"SetWindowLongW",3}, [GET_LONG]={"GetWindowLongW",2},
    [ENABLE]={"EnableWindow",2}, [FOCUS]={"SetFocus",1}, [WINDOW]={"GetWindow",2}, [PARENT]={"GetParent",1},
    [RECTANGLE]={"GetWindowRect",2}, [MOVE]={"MoveWindow",6}, [POSITION]={"SetWindowPos",7}, [SHOW]={"ShowWindow",2},
    [MAP]={"MapWindowPoints",4}
};

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static HWND native_window(R86Modal *d, uint32_t id)
{
    R86ModalHandle *handle = r86_modal_find(d, id);
    if (handle) return handle->native;
    R86Window *regular = id ? r86_window_lookup(d->bridge, id) : NULL;
    return regular ? regular->host.window : NULL;
}

static int map_points(R86Modal *d, const uint32_t *a, uint32_t *value)
{
    POINT points[64];
    HWND from = native_window(d, a[0]), to = native_window(d, a[1]);
    if ((a[0] && !from) || (a[1] && !to) || !a[3] || a[3] > ARRAYSIZE(points)) return 1;
    uint8_t *out = r86_process_span(d->bridge->process, a[2], 8 * a[3], 1);
    if (!out) return fault(value, a[2]);
    for (unsigned i = 0; i < a[3]; ++i)
        points[i] = (POINT){(int32_t)pe_u32(out + 8 * i), (int32_t)pe_u32(out + 8 * i + 4)};
    SetLastError(0);
    *value = (uint32_t)MapWindowPoints(from, to, points, a[3]);
    if (!*value && GetLastError()) return 1;
    for (unsigned i = 0; i < a[3]; ++i) {
        r86_put_u32(out + 8 * i, (uint32_t)points[i].x);
        r86_put_u32(out + 8 * i + 4, (uint32_t)points[i].y);
    }
    return 1;
}

static int rectangle(R86Modal *d, HWND window, uint32_t address, uint32_t *value)
{
    uint8_t *out = r86_process_span(d->bridge->process, address, 16, 1);
    if (!out) return fault(value, address);
    RECT rect;
    if (!GetWindowRect(window, &rect)) return 1;
    const LONG fields[] = {rect.left, rect.top, rect.right, rect.bottom};
    for (unsigned i = 0; i < ARRAYSIZE(fields); ++i) r86_put_u32(out + 4 * i, (uint32_t)fields[i]);
    *value = 1;
    return 1;
}

static int combo_message(R86Modal *d, HWND item, const uint32_t *a, uint32_t *value)
{
    wchar_t cls[24];
    *value = UINT32_MAX;
    if (!item || !GetClassNameW(item, cls, ARRAYSIZE(cls)) || _wcsicmp(cls, L"ComboBox"))
        return 1;
    UINT msg = a[0];
    switch (msg) {
    case CB_GETCOUNT: case CB_GETCURSEL: case CB_SETCURSEL:
        *value = (uint32_t)SendMessageW(item, msg, (WPARAM)(INT_PTR)(int32_t)a[1], 0);
        return 1;
    case CB_ADDSTRING: case CB_FINDSTRINGEXACT: {
        uint32_t style = (uint32_t)GetWindowLongW(item, GWL_STYLE);
        if ((style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)) && !(style & CBS_HASSTRINGS)) return 1;
        uint16_t text[1024];
        int read = r86_window_text(d->bridge, a[2], text, ARRAYSIZE(text), value);
        if (read != 1) return read < 0 ? -1 : 1;
        *value = (uint32_t)SendMessageW(item, msg, (WPARAM)(INT_PTR)(int32_t)a[1], (LPARAM)text);
        return 1;
    }
    default: return 1;
    }
}

static int item_operation(R86Modal *d, HWND dialog, unsigned op, const uint32_t *a, uint32_t *value)
{
    if (dialog != d->root) return 1;
    HWND item = GetDlgItem(dialog, (int32_t)a[1]);
    if (!item) return 1;
    switch (op) {
    case DLG_ITEM: *value = r86_modal_handle(d, item); break;
    case SEND_ITEM: return combo_message(d, item, a + 2, value);
    case CHECK: *value = CheckDlgButton(dialog, (int32_t)a[1], a[2]) != 0; break;
    case IS_CHECKED: *value = IsDlgButtonChecked(dialog, (int32_t)a[1]); break;
    default: {
        R86Window view = {.bridge=d->bridge, .host={.window=item}};
        if (op == SET_ITEM_TEXT) return r86_window_write_text(&view, a[2], value);
        return r86_window_read_text(&view, a[2], a[3], value);
    }
    }
    return 1;
}

static int send_message(R86Modal *d, HWND window, const uint32_t *a, uint32_t *value)
{
    R86Window view = {.bridge=d->bridge, .host={.window=window}};
    switch (a[1]) {
    case WM_SETTEXT: return r86_window_write_text(&view, a[3], value);
    case WM_GETTEXT: return r86_window_read_text(&view, a[3], a[2], value);
    case WM_GETTEXTLENGTH: *value = r86_window_text_length(&view); return 1;
    default: return combo_message(d, window, a + 1, value);
    }
}

static int window_operation(R86Modal *d, R86ModalHandle *handle, unsigned op, const uint32_t *a, uint32_t *value)
{
    HWND w = handle->native;
    switch (op) {
    case END: if (w == d->root) *value = EndDialog(w, (int32_t)a[1]) != 0; break;
    case SEND: return send_message(d, w, a, value);
    case TEXT_LENGTH: *value = (uint32_t)GetWindowTextLengthW(w); break;
    case SET_LONG: case GET_LONG:
        if ((int32_t)a[1] == GWLP_USERDATA) {
            *value = handle->userdata;
            if (op == SET_LONG) handle->userdata = a[2];
        }
        break;
    case ENABLE: *value = EnableWindow(w, a[1] != 0) != 0; break;
    case FOCUS: *value = r86_modal_handle(d, SetFocus(w)); break;
    case WINDOW: if (a[1] <= GW_CHILD) *value = r86_modal_handle(d, GetWindow(w, a[1])); break;
    case PARENT: *value = r86_modal_handle(d, GetParent(w)); break;
    case RECTANGLE: return rectangle(d, w, a[1], value);
    case MOVE: *value = MoveWindow(w, (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], (int32_t)a[4], a[5] != 0) != 0; break;
    case POSITION:
        if (a[6] & SWP_NOZORDER)
            *value = SetWindowPos(w, NULL, (int32_t)a[2], (int32_t)a[3], (int32_t)a[4], (int32_t)a[5], a[6]) != 0;
        break;
    case SHOW: *value = ShowWindow(w, (int32_t)a[1]) != 0; break;
    default: {
        R86Window view = {.bridge=d->bridge, .host={.window=w}};
        if (op == SET_TEXT) return r86_window_write_text(&view, a[1], value);
        return r86_window_read_text(&view, a[1], a[2], value);
    }
    }
    return 1;
}

int r86_modal_items(R86Modal *d, const char *name, uint32_t va, uint32_t *argc, uint32_t *value)
{
    unsigned op = 0;
    while (op < ARRAYSIZE(apis) && strcmp(apis[op].name, name)) ++op;
    if (op == ARRAYSIZE(apis)) return 0;
    unsigned words = apis[op].words;
    const uint8_t *raw = r86_process_span(d->bridge->process, va, words * 4, 0);
    if (!raw || *argc < words) return fault(value, va);
    R86ModalHandle *handle = r86_modal_find(d, pe_u32(raw));
    if (!handle && (op != MAP || !r86_modal_find(d, pe_u32(raw + 4)))) return 0;
    uint32_t a[7];
    for (unsigned i = 0; i < words; ++i) a[i] = pe_u32(raw + 4 * i);
    *argc = words;
    *value = 0;
    if (op == MAP) return map_points(d, a, value);
    if (op < END) return item_operation(d, handle->native, op, a, value);
    return window_operation(d, handle, op, a, value);
}
#endif
