#include "window_gdi_internal.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <commctrl.h>
#endif

R86GdiObject *r86_gdi_find(const R86GdiBridge *gdi, uint32_t id)
{
    for (R86GdiObject *object = gdi->objects; object; object = object->next)
        if (object->id == id) return object;
    return NULL;
}

R86GdiObject *r86_gdi_dc(const R86GdiBridge *gdi, uint32_t id)
{
    R86GdiObject *object = r86_gdi_find(gdi, id);
    if (!object || object->kind > WINDOW_DC) return NULL;
    if (object->kind == WINDOW_DC && !object->native) return NULL;
    if (object->kind == WINDOW_DC && object->owner &&
        !r86_window_lookup(gdi->window, (uint32_t)object->owner)) return NULL;
    return object;
}

R86GdiObject *r86_gdi_track(R86GdiBridge *gdi, R86GdiKind kind, uintptr_t native, uintptr_t owner)
{
    if (gdi->next_id == UINT32_C(0x72000000)) return NULL;
    R86GdiObject *object = calloc(1, sizeof *object);
    if (!object) return NULL;
    if (!gdi->next_id) gdi->next_id = UINT32_C(0x71000000);
    *object = (R86GdiObject){.next = gdi->objects, .id = gdi->next_id++, .kind = kind,
                            .native = native, .owner = owner};
#ifndef _WIN32
    object->background_color = 0xffffff;
    object->map_mode = 1;
    object->background_mode = 2; /* OPAQUE */
#endif
    gdi->objects = object;
    return object;
}

static int release_native(const R86GdiObject *object)
{
#ifdef _WIN32
    switch (object->kind) {
    case WINDOW_DC: return 0; /* Released against its translated owner. */
    case MEMORY_DC: return DeleteDC((HDC)object->native) != 0;
    case BORROWED: return 1;
    case IMAGE_LIST: return ImageList_Destroy((HIMAGELIST)object->native) != 0;
    default: return DeleteObject((HGDIOBJ)object->native) != 0;
    }
#else
    (void)object;
    return 1;
#endif
}

uint32_t r86_gdi_new_handle(R86GdiBridge *gdi, R86GdiKind kind, uintptr_t native, uintptr_t owner)
{
    if (!native) return 0;
    R86GdiObject *object = r86_gdi_track(gdi, kind, native, owner);
    if (object) return object->id;
    release_native(&(R86GdiObject){.native = native, .kind = kind, .owner = owner});
    return 0;
}

static int release(R86GdiBridge *gdi, const uint32_t *a, R86GdiOp op)
{
    uint32_t id = a[op == RELEASE_DC ? 1 : 0];
    R86GdiObject **slot = &gdi->objects;
    while (*slot && (*slot)->id != id) slot = &(*slot)->next;
    if (!*slot) return 0;
    R86GdiObject *object = *slot;
    switch (op) {
    case RELEASE_DC:
        if (object->kind != WINDOW_DC || object->owner != a[0] || object->paint) return 0;
        break;
    case DELETE_DC:
        if (object->kind != MEMORY_DC) return 0;
        break;
    default:
        if (object->kind == BORROWED) return 1; /* Stock objects remain valid. */
        if (object->kind != FONT && object->kind != GDI_BITMAP &&
            object->kind != GDI_BRUSH && object->kind != GDI_PEN && object->kind != GDI_REGION) return 0;
#ifndef _WIN32
        for (R86GdiObject *dc = gdi->objects; dc; dc = dc->next)
            if (dc->selected_font == id || dc->selected_bitmap == id ||
                dc->selected_brush == id || dc->selected_pen == id) return 0;
#endif
        break;
    }
#if defined(_WIN32)
    if (op == RELEASE_DC) {
        R86Window *window = r86_window_lookup(gdi->window, a[0]);
        if ((a[0] && !window) || !ReleaseDC(window ? window->host.window : NULL, (HDC)object->native))
            return 0;
    } else
#endif
    if (!release_native(object)) return 0;
    if (op == DELETE_DC || op == RELEASE_DC) r86_gdi_forget_dc(gdi, object);
    else r86_gdi_forget(gdi, object);
    return 1;
}

static uint32_t device(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a)
{
    if (op == GET_DC || op == GET_WINDOW_DC) {
        R86Window *w = r86_window_lookup(gdi->window, a[0]);
        if (a[0] && !w) return 0;
#ifdef _WIN32
        HWND owner = w ? w->host.window : NULL;
        HDC dc = op == GET_WINDOW_DC ? GetWindowDC(owner) : GetDC(owner);
        R86GdiObject *object = dc ? r86_gdi_track(gdi, WINDOW_DC, (uintptr_t)dc, a[0]) : NULL;
        if (dc && !object) ReleaseDC(owner, dc);
        return object ? object->id : 0;
#else
        return r86_gdi_new_handle(gdi, WINDOW_DC, 1, a[0]);
#endif
    }
    R86GdiObject *dc = r86_gdi_dc(gdi, a[0]);
    if (a[0] && !dc) return 0;
    if (op == CREATE_DC) {
#ifdef _WIN32
        return r86_gdi_new_handle(gdi, MEMORY_DC, (uintptr_t)CreateCompatibleDC(dc ? (HDC)dc->native : NULL), 0);
#else
        return r86_gdi_new_handle(gdi, MEMORY_DC, 1, 0);
#endif
    }
    if (!dc) return 0;
    if (op == CREATE_BITMAP) {
#ifdef _WIN32
        return r86_gdi_new_handle(gdi, GDI_BITMAP, (uintptr_t)CreateCompatibleBitmap((HDC)dc->native,
                          (int32_t)a[1], (int32_t)a[2]), 0);
#else
        return (int32_t)a[1] >= 0 && (int32_t)a[2] >= 0 ? r86_gdi_new_handle(gdi, GDI_BITMAP, 1, 0) : 0;
#endif
    }
#ifdef _WIN32
    return (uint32_t)GetDeviceCaps((HDC)dc->native, (int32_t)a[1]);
#else
    switch (a[1]) {
    case 8: return 1024; /* HORZRES */
    case 10: return 768; /* VERTRES */
    case 12: return 32;  /* BITSPIXEL */
    case 14: return 1;   /* PLANES */
    case 88: case 90: return 96; /* LOGPIXELSX/Y */
    default: return 0;
    }
#endif
}

static uint32_t stock(R86GdiBridge *gdi, uint32_t index)
{
#ifdef _WIN32
    uintptr_t object = (uintptr_t)GetStockObject((int32_t)index);
    if (!object) return 0;
    for (const R86GdiObject *item = gdi->objects; item; item = item->next)
        if (item->kind == BORROWED && item->native == object) return item->id;
    return r86_gdi_new_handle(gdi, BORROWED, object, 0);
#else
    if (index > 19 || index == 9) return 0;
    for (const R86GdiObject *item = gdi->objects; item; item = item->next)
        if (item->kind == BORROWED && item->stock == index) return item->id;
    R86GdiObject *object = r86_gdi_track(gdi, BORROWED, 0, 0);
    if (!object) return 0;
    object->stock = index;
    return object->id;
#endif
}

static uint32_t select_object(R86GdiBridge *gdi, const uint32_t *a)
{
    R86GdiObject *dc = r86_gdi_dc(gdi, a[0]);
    R86GdiObject *object = r86_gdi_find(gdi, a[1]);
    if (!dc || !object || object->kind <= WINDOW_DC || object->kind == IMAGE_LIST || object->kind == GDI_REGION) return 0;
#ifdef _WIN32
    if (object->owner && object->owner != dc->id) return 0;
    DWORD kind = GetObjectType((HGDIOBJ)object->native);
    if (kind != OBJ_FONT && kind != OBJ_BITMAP && kind != OBJ_PEN &&
        kind != OBJ_EXTPEN && kind != OBJ_BRUSH) return 0;
    DWORD slot = kind == OBJ_EXTPEN ? OBJ_PEN : kind;
    uintptr_t previous = (uintptr_t)GetCurrentObject((HDC)dc->native, slot);
    if (!previous) return 0;
    R86GdiObject *old = gdi->objects;
    while (old && (old->native != previous || old->kind <= WINDOW_DC ||
                   old->kind == IMAGE_LIST || (old->owner && old->owner != dc->id)))
        old = old->next;
    R86GdiObject *pending = NULL;
    if (!old) {
        pending = r86_gdi_track(gdi, BORROWED, previous, kind == OBJ_BITMAP ? dc->id : 0);
        if (!pending) return 0;
    }
    HGDIOBJ result = SelectObject((HDC)dc->native, (HGDIOBJ)object->native);
    if (result && result != HGDI_ERROR) {
        if (kind == OBJ_BITMAP) dc->selected_bitmap = object->kind == GDI_BITMAP ? object->id : 0;
        return old ? old->id : pending->id;
    }
    if (pending) {
        gdi->objects = pending->next;
        free(pending);
    }
    return 0;
#else
    if (object->kind == GDI_BITMAP) {
        uint32_t old = dc->selected_bitmap;
        dc->selected_bitmap = object->id;
        return old;
    }
    if (object->kind == GDI_BRUSH || (object->kind == BORROWED && (object->stock <= 5 || object->stock == 18))) {
        uint32_t old = dc->selected_brush ? dc->selected_brush : stock(gdi, 0); /* WHITE_BRUSH */
        dc->selected_brush = object->id;
        return old;
    }
    if (object->kind == GDI_PEN || (object->kind == BORROWED &&
        ((object->stock >= 6 && object->stock <= 8) || object->stock == 19))) {
        uint32_t old = dc->selected_pen ? dc->selected_pen : stock(gdi, 7); /* BLACK_PEN */
        dc->selected_pen = object->id;
        return old;
    }
    uint32_t old = dc->selected_font ? dc->selected_font : stock(gdi, 13); /* SYSTEM_FONT */
    dc->selected_font = object->id;
    return old;
#endif
}

static uint32_t drawing_mode(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a)
{
    R86GdiObject *dc = r86_gdi_dc(gdi, a[0]);
    if (!dc) return op == BACKGROUND_MODE ? 0 : UINT32_MAX;
#ifdef _WIN32
    switch (op) {
    case TEXT_ALIGN: return SetTextAlign((HDC)dc->native, a[1]);
    case TEXT_COLOR: return SetTextColor((HDC)dc->native, a[1]);
    case BACKGROUND_COLOR: return SetBkColor((HDC)dc->native, a[1]);
    case MAP_MODE: return (uint32_t)SetMapMode((HDC)dc->native, (int)a[1]);
    case SET_LAYOUT: return SetLayout((HDC)dc->native, a[1]);
    default: return (uint32_t)SetBkMode((HDC)dc->native, (int)a[1]);
    }
#else
    uint32_t *slot;
    switch (op) {
    case TEXT_ALIGN: if (a[1] & ~UINT32_C(0x11f)) return UINT32_MAX; slot = &dc->text_align; break;
    case TEXT_COLOR: slot = &dc->text_color; break;
    case BACKGROUND_COLOR: slot = &dc->background_color; break;
    case SET_LAYOUT:
        if (a[1] & ~UINT32_C(9)) return UINT32_MAX; /* LAYOUT_RTL | LAYOUT_BITMAPORIENTATIONPRESERVED. */
        slot = &dc->layout;
        break;
    case MAP_MODE:
        if (!a[1] || a[1] > 8) return 0;
        slot = &dc->map_mode;
        break;
    default:
        if (a[1] != 1 && a[1] != 2) return 0;
        slot = &dc->background_mode;
        break;
    }
    uint32_t previous = *slot;
    *slot = a[1];
    return previous;
#endif
}

uint32_t r86_gdi_control_font(R86GdiBridge *gdi, uintptr_t native)
{
    if (!gdi) return 0;
#ifdef _WIN32
    if (!native) return 0;
    for (const R86GdiObject *item = gdi->objects; item; item = item->next)
        if ((item->kind == FONT || item->kind == BORROWED) && item->native == native) return item->id;
    R86GdiObject *font = r86_gdi_track(gdi, BORROWED, native, 0);
    return font ? font->id : 0;
#else
    (void)native;
    return stock(gdi, 17); /* DEFAULT_GUI_FONT */
#endif
}

int r86_gdi_font_handle(const R86GdiBridge *gdi, uint32_t id, uintptr_t *native)
{
    *native = 0;
    if (!id) return 1;
    const R86GdiObject *font = gdi ? r86_gdi_find(gdi, id) : NULL;
    if (!font || (font->kind != FONT && font->kind != BORROWED)) return 0;
#ifdef _WIN32
    if (font->kind == BORROWED && GetObjectType((HGDIOBJ)font->native) != OBJ_FONT) return 0;
#else
    if (font->kind == BORROWED &&
        ((font->stock < 10 || font->stock > 17) || font->stock == 15)) return 0;
#endif
    *native = font->native;
    return 1;
}

void r86_gdi_release_window_dcs(R86GdiBridge *gdi)
{
#ifdef _WIN32
    for (R86GdiObject *item = gdi->objects; item; item = item->next) {
        if (item->kind != WINDOW_DC || !item->native) continue;
        R86Window *w = r86_window_lookup(gdi->window, (uint32_t)item->owner);
        if (item->paint) {
            if (w) r86_gdi_end_paint(w, item);
        } else if (!item->owner || w) ReleaseDC(w ? w->host.window : NULL, (HDC)item->native);
        item->native = 0;
    }
#else
    (void)gdi;
#endif
}

void r86_gdi_close(R86GdiBridge *gdi)
{
    r86_gdi_release_window_dcs(gdi);
    for (R86GdiObject *item = gdi->objects; item; item = item->next)
        if (item->kind == MEMORY_DC) release_native(item);
    while (gdi->objects) {
        R86GdiObject *item = gdi->objects;
        if (item->kind == FONT || item->kind == GDI_BITMAP || item->kind == GDI_BRUSH ||
            item->kind == GDI_PEN || item->kind == IMAGE_LIST)
            release_native(item);
        r86_gdi_forget(gdi, item);
    }
}

void r86_gdi_forget(R86GdiBridge *gdi, R86GdiObject *object)
{
    R86GdiObject **slot = &gdi->objects;
    while (*slot != object) slot = &(*slot)->next;
    *slot = object->next;
    if (object->section) r86_mapping_unpin(gdi->mapping, object->section);
    else if (object->pixels_va) r86_process_free_local(gdi->window->process, object->pixels_va);
    free(object->paint);
    free(object);
}

void r86_gdi_forget_dc(R86GdiBridge *gdi, R86GdiObject *object)
{
    uint32_t id = object->id;
    r86_gdi_forget(gdi, object);
    /* A default bitmap belongs to its DC. Retire aliases before handle reuse. */
    R86GdiObject **link = &gdi->objects;
    while (*link) {
        R86GdiObject *item = *link;
        if (item->kind == BORROWED && item->owner == id) {
            *link = item->next;
            free(item);
        } else link = &item->next;
    }
}

static const char *library(unsigned op)
{
    if (op <= RELEASE_DC || op == LOAD_BITMAP || op == LOAD_BITMAP_RESOURCE ||
        op == COPY_BITMAP || op == DRAW_TEXT || op == ICON_INFO || op == CREATE_ICON_INDIRECT) return "USER32.dll";
    return op >= CREATE_LIST && op <= DESTROY_LIST ? "COMCTL32.dll" : "GDI32.dll";
}

int r86_gdi_dispatch(R86GdiBridge *gdi, const R86ProcessImport *symbol, uint32_t va,
                     uint32_t *argc, uint32_t *value)
{
    if (r86_same_dll(symbol->dll, "USER32.dll")) {
        int status = r86_gdi_window_paint(gdi, symbol->name, va, argc, value);
        if (status) return status;
    }
    static const struct { const char *name; unsigned words; } apis[] = {
        [GET_DC] = {"GetDC", 1}, [GET_WINDOW_DC] = {"GetWindowDC", 1}, [RELEASE_DC] = {"ReleaseDC", 2},
        [CREATE_DC] = {"CreateCompatibleDC", 1}, [DELETE_DC] = {"DeleteDC", 1},
        [CREATE_BITMAP] = {"CreateCompatibleBitmap", 3}, [CREATE_FONT_A] = {"CreateFontIndirectA", 1},
        [CREATE_FONT_W] = {"CreateFontIndirectW", 1}, [DEVICE_CAPS] = {"GetDeviceCaps", 2},
        [STOCK] = {"GetStockObject", 1}, [SELECT] = {"SelectObject", 2}, [DELETE_OBJECT] = {"DeleteObject", 1},
        [FONT_METRICS] = {"GetTextMetricsW", 2}, [TEXT_SIZE_A] = {"GetTextExtentPoint32A", 4},
        [TEXT_SIZE_W] = {"GetTextExtentPoint32W", 4},
        [TEXT_EXTENT_A] = {"GetTextExtentExPointA", 7}, [TEXT_EXTENT_W] = {"GetTextExtentExPointW", 7},
        [TEXT_ALIGN] = {"SetTextAlign", 2}, [TEXT_COLOR] = {"SetTextColor", 2},
        [BACKGROUND_COLOR] = {"SetBkColor", 2}, [BACKGROUND_MODE] = {"SetBkMode", 2}, [MAP_MODE] = {"SetMapMode", 2},
        [SET_LAYOUT] = {"SetLayout", 2},
        [ENUM_FONT] = {"EnumFontsW", 4}, [LOAD_BITMAP] = {"LoadImageW", 6}, [COPY_BITMAP] = {"CopyImage", 5},
        [LOAD_BITMAP_RESOURCE] = {"LoadBitmapW", 2},
        [OBJECT_INFO] = {"GetObjectW", 3}, [CREATE_LIST] = {"ImageList_Create", 5},
        [ADD_LIST_MASKED] = {"ImageList_AddMasked", 3}, [DESTROY_LIST] = {"ImageList_Destroy", 1},
        [DRAW_TEXT] = {"DrawTextW", 5}, [CREATE_DIB] = {"CreateDIBSection", 6},
        [ICON_INFO] = {"GetIconInfo", 2}, [CREATE_ICON_INDIRECT] = {"CreateIconIndirect", 1}
    };
    unsigned op = 0;
    while (op < sizeof apis / sizeof apis[0] && strcmp(symbol->name, apis[op].name)) ++op;
    if (op == sizeof apis / sizeof apis[0] ||
        !r86_same_dll(symbol->dll, library(op))) return r86_gdi_paint(gdi, symbol, va, argc, value);
    unsigned words = apis[op].words;
    const uint8_t *frame = r86_process_span(gdi->window->process, va, 4 * words, 0);
    if (*argc < words || !frame) { *value = va; return -1; }
    uint32_t a[7];
    for (unsigned i = 0; i < words; ++i) a[i] = pe_u32(frame + 4 * i);
    *argc = words;
    switch (op) {
    case GET_DC: case GET_WINDOW_DC: case CREATE_DC: case CREATE_BITMAP: case DEVICE_CAPS:
        *value = device(gdi, op, a); break;
    case RELEASE_DC: case DELETE_DC: case DELETE_OBJECT: *value = release(gdi, a, op); break;
    case STOCK: *value = stock(gdi, a[0]); break;
    case SELECT: *value = select_object(gdi, a); break;
    case TEXT_ALIGN: case TEXT_COLOR: case BACKGROUND_COLOR: case BACKGROUND_MODE: case MAP_MODE: case SET_LAYOUT:
        *value = drawing_mode(gdi, op, a); break;
    case ENUM_FONT: return r86_gdi_enum_fonts(gdi, a, value);
    case DRAW_TEXT: return r86_gdi_font(gdi, op, a, value);
    case ICON_INFO: case CREATE_ICON_INDIRECT:
        *value = 0;
        return r86_gdi_icon(gdi, op, a, value);
    default: return op >= LOAD_BITMAP ? r86_gdi_images(gdi, op, a, value)
                                     : r86_gdi_font(gdi, op, a, value);
    }
    return 1;
}
