/* Win86emu's yact_RegisterClassW translates the guest class into a host
 * WNDPROC trampoline. The host never receives guest function or data pointers. */
#include "window_internal.h"
#include "window_imports.h"
#include "window_gdi.h"
#include "pe_bytes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void r86_window_bridge_init(R86WindowBridge *b, const R86PeImage *image)
{
    *b = (R86WindowBridge){.image = image, .next_hwnd = 0x10001, .next_atom = 0xc000};
}

void r86_window_bridge_close(R86WindowBridge *b)
{
    r86_window_layout_close(b);
    r86_window_queue_close(b);
    if (!b->objects) { r86_window_menu_close(b); return; }
    /* Closing one HWND can pump messages for others. Disable guest input first. */
    for (unsigned i = 0; i < R86_WINDOWS; ++i) b->objects->windows[i].host.accept_input = 0;
    for (unsigned i = R86_WINDOWS; i--;) {
        R86Window *w = &b->objects->windows[i];
        r86_window_timers_close(w);
        r86_window_host_close(&w->host);
        r86_window_toolbar_close(w);
        r86_window_tab_close(w);
    }
    for (unsigned i = 0; i < R86_WINDOW_CLASSES; ++i)
        if (b->objects->classes[i].atom) r86_window_host_unregister(&b->objects->classes[i].host);
    free(b->objects);
    b->objects = NULL;
    r86_window_menu_close(b);
}

/* Only posting may look up a window owned by another guest thread. The
 * execution gate protects these records, and this lookup calls no host APIs. */
R86Window *r86_window_find(R86WindowBridge *b, uint32_t id)
{
    if (!b->objects || !id) return NULL;
    for (unsigned i = 0; i < R86_WINDOWS; ++i) {
        R86Window *w = b->objects->windows+i;
        if (w->hwnd == id && w->host.window) return w;
    }
    return NULL;
}

R86Window *r86_window_lookup(R86WindowBridge *b, uint32_t id)
{
    R86Window *w = r86_window_find(b, id);
    return w && r86_window_host_live(&w->host) ? w : NULL;
}

const uint8_t *r86_window_span(const R86PeImage *image, uint32_t va, size_t bytes)
{
    if (!va || va < image->base) return NULL;
    size_t offset = va - image->base;
    if (offset >= image->size || bytes > image->size - offset) return NULL;
    return image->bytes + offset;
}

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

/* Copy a complete UTF-16 string, including its terminator, into host-owned storage. */
int r86_window_text(R86WindowBridge *b, uint32_t va, uint16_t *out, size_t cap, uint32_t *value)
{
    int low = 0;
    for (size_t i = 0; i < cap; ++i) {
        const uint8_t *p = r86_window_span(b->image, va, 2);
        if (!p) return fault(value, va);
        uint16_t unit = out[i] = pe_u16(p);
        if (!unit) return !low;
        if (low != (unit >= 0xdc00 && unit <= 0xdfff)) return 0;
        low = unit >= 0xd800 && unit <= 0xdbff;
        va += 2;
    }
    return 0;
}

int r86_window_dup_text(R86WindowBridge *b, uint32_t va, uint16_t **out, uint32_t *value)
{
    uint16_t text[1024];
    int status = r86_window_text(b, va, text, sizeof text / sizeof *text, value);
    if (status != 1) return status;
    size_t n = 0;
    while (text[n]) ++n;
    size_t bytes = (n + 1) * sizeof *text;
    *out = malloc(bytes);
    if (!*out) return 0;
    memcpy(*out, text, bytes);
    return 1;
}

static uint16_t fold(uint16_t c)
{
    return c >= 'A' && c <= 'Z' ? (uint16_t)(c + ('a' - 'A')) : c;
}

static int same_name(const uint16_t *a, const uint16_t *b)
{
    while (*a && fold(*a) == fold(*b)) { ++a; ++b; }
    return fold(*a) == fold(*b);
}

int r86_window_class(R86WindowBridge *b, uint32_t id, R86WindowClass **out, uint32_t *value)
{
    uint16_t text[R86_CLASS_NAME_UNITS + 1];
    *out = NULL;
    if (!b->objects) return 1;
    if (id > UINT16_MAX) {
        int ok = r86_window_text(b, id, text, R86_CLASS_NAME_UNITS + 1, value);
        if (ok <= 0) return ok;
    }
    for (unsigned i = 0; i < R86_WINDOW_CLASSES; ++i) {
        R86WindowClass *wc = b->objects->classes+i;
        if (wc->atom && (id <= UINT16_MAX ? (id == wc->atom) : same_name(text, wc->name))) {
            *out = wc;
            break;
        }
    }
    return 1;
}

static R86WindowClass *new_class_slot(R86WindowBridge *b, const uint16_t *name)
{
    R86WindowClass *slot = NULL;
    for (unsigned i = 0; i < R86_WINDOW_CLASSES; ++i) {
        R86WindowClass *wc = b->objects->classes+i;
        if (wc->atom && same_name(wc->name, name)) return NULL;
        if (!wc->atom && !slot) slot = wc;
    }
    return slot;
}

static int class_decor(R86WindowBridge *b, const uint8_t *raw, int ex, R86WindowDecor *decor)
{
    return r86_gdi_class_brush(b->gdi, pe_u32(raw+28), &decor->background_brush) &&
        r86_icons_host(b->icons, pe_u32(raw+20), 0, &decor->icon) &&
        r86_icons_host(b->icons, ex ? pe_u32(raw+40) : 0, 0, &decor->small_icon) &&
        r86_icons_host(b->icons, pe_u32(raw+24), 1, &decor->cursor);
}

static int register_class(R86WindowBridge *b, uint32_t address, int ex, uint32_t *value)
{
    if (!address || b->next_atom > UINT16_MAX) return 1;
    const uint8_t *raw = r86_window_span(b->image, address, ex ? 48 : 40);
    if (!raw) return fault(value, address);
    if (ex) {
        if (pe_u32(raw) != 48) return 1;
        raw += 4;
    }
    uint32_t proc = pe_u32(raw + 4), name = pe_u32(raw + 36);
    if (!name || !proc || pe_u32(raw + 16) != b->image->base) return 1;
    uint32_t code = b->image->base + b->image->code_rva;
    if (proc < code || proc - code >= b->image->code_size) return fault(value, proc);
    if (pe_u32(raw + 8) || pe_u32(raw + 12) > R86_WINDOW_EXTRA) return 1;
    if (!b->objects) b->objects = calloc(1, sizeof *b->objects);
    if (!b->objects) return 1;
    uint16_t text[R86_CLASS_NAME_UNITS+1];
    int ok = r86_window_text(b, name, text, R86_CLASS_NAME_UNITS+1, value);
    if (ok != 1 || !text[0]) return ok < 0 ? -1 : 1;
    R86WindowClass *slot = new_class_slot(b, text);
    if (!slot) return 1;
    uint32_t menu = pe_u32(raw+32);
    if (menu > UINT16_MAX) {
        ok = r86_window_text(b, menu, slot->menu_name, R86_CLASS_NAME_UNITS+1, value);
        if (ok != 1) return ok < 0 ? -1 : 1;
    }
    uint32_t style = pe_u32(raw);
    R86WindowDecor decor;
    if (!class_decor(b, raw, ex, &decor)) return 1;
    if (!r86_window_host_register(&slot->host, text, style, &decor)) return 1;
    size_t len = 0;
    while (text[len]) ++len;
    memcpy(slot->name, text, (len+1) * sizeof *text);
    slot->wndproc = proc; slot->style = style; slot->instance = b->image->base;
    slot->extra = pe_u32(raw+12); slot->menu_id = menu <= UINT16_MAX ? menu : 0;
    slot->icon = pe_u32(raw+20); slot->cursor = pe_u32(raw+24);
    slot->background = pe_u32(raw+28); slot->small_icon = ex ? pe_u32(raw+40) : 0;
    *value = slot->atom = b->next_atom++;
    if (b->trace) {
        fputs("stage=window status=registered class=", stderr);
        for (size_t i = 0; i < len; ++i) {
            if (text[i] >= 33 && text[i] <= 126 && text[i] != '\\') fputc(text[i], stderr);
            else fprintf(stderr, "\\u%04x", (unsigned)text[i]);
        }
        fputc('\n', stderr);
    }
    return 1;
}

static int unregister_class(R86WindowBridge *b, const uint32_t *a, uint32_t *value)
{
    if (a[1] != b->image->base) return 1;
    R86WindowClass *wc;
    int found = r86_window_class(b, a[0], &wc, value);
    if (found < 0) return -1;
    if (wc && r86_window_host_unregister(&wc->host)) { *wc = (R86WindowClass){0}; *value = 1; }
    return 1;
}

static const struct { const char *name; unsigned words; uint32_t token; } exports[] = {
    {"RegisterClassW", 1, R86_API_REGISTER_CLASS_W}, {"RegisterClassExW", 1, 0},
    {"CreateWindowExW", 12, R86_API_CREATE_WINDOW_EX_W}, {"CreateStatusWindowW", 4, 0},
    {"SendMessageW", 4, R86_API_SEND_MESSAGE_W}, {"DestroyWindow", 1, R86_API_DESTROY_WINDOW},
    {"UnregisterClassW", 2, R86_API_UNREGISTER_CLASS_W}, {"DefWindowProcW", 4, 0},
    {"GetDlgCtrlID", 1, 0}, {"GetParent", 1, 0}, {"SetParent", 2, 0},
    {"IsWindow", 1, 0}, {"IsWindowUnicode", 1, 0}, {"IsChild", 2, 0},
    {"GetWindowLongW", 2, 0}, {"SetWindowLongW", 3, 0}, {"CallWindowProcW", 5, 0},
    {"GetDlgItem", 2, 0}, {"SetDlgItemTextW", 3, 0}, {"SetDlgItemInt", 4, 0},
    {"GetDlgItemTextW", 4, 0}, {"DragAcceptFiles", 2, 0}
};

int r86_window_named_dispatch(R86WindowBridge *b, const char *name, uint32_t args_va,
                              uint32_t *argc, uint32_t *value)
{
    for (unsigned i = 0; i < sizeof exports / sizeof exports[0]; ++i) {
        if (strcmp(name, exports[i].name)) continue;
        unsigned n = exports[i].words;
        const uint8_t *frame = r86_window_span(b->image, args_va, 4*n);
        if (*argc < n || !frame) return fault(value, args_va);
        uint32_t a[12];
        for (unsigned j = 0; j < n; ++j) a[j] = pe_u32(frame+4*j);
        *argc = n; *value = 0;
        if (!strcmp(name, "RegisterClassW") || !strcmp(name, "RegisterClassExW"))
            return register_class(b, a[0], !strcmp(name,"RegisterClassExW"), value);
        if (!strcmp(name, "UnregisterClassW")) return unregister_class(b, a, value);
        return r86_window_instance(b, name, a, value);
    }
    int geometry = r86_window_geometry(b, name, args_va, argc, value);
    if (geometry) return geometry;
    int layout = r86_window_layout_dispatch(b, name, args_va, argc, value);
    if (layout) return layout;
    int input = r86_window_input_dispatch(b, name, args_va, argc, value);
    if (input) return input;
    int menu = r86_window_menu_dispatch(b, name, args_va, argc, value);
    return menu ? menu : r86_window_queue_dispatch(b, name, args_va, argc, value);
}

int r86_window_dispatch(void *context, uint32_t target, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    for (unsigned i = 0; target && i < sizeof exports / sizeof exports[0]; ++i)
        if (target == exports[i].token)
            return r86_window_named_dispatch(context, exports[i].name, args_va, argc, value);
    return 0;
}
