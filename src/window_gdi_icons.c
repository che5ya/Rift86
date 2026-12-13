/* Translate the 20-byte x86 ICONINFO and track the bitmaps owned by its caller. */
#include "window_gdi_internal.h"
#include "pe_bytes.h"

enum { ICONINFO_BYTES = 20, BAD_HANDLE = 6, NO_MEMORY = 8 };

static int fail(R86GdiBridge *gdi, uint32_t error)
{
    if (gdi->window->last_error) *gdi->window->last_error = error;
    return 1;
}

static int pack_bitmaps(R86GdiBridge *gdi, uint8_t *out, const uint32_t *fields,
                        uintptr_t mask, uintptr_t color, uint32_t *value)
{
    R86GdiObject *m = mask ? r86_gdi_track(gdi, GDI_BITMAP, mask, 0) : NULL;
    R86GdiObject *c = m && color ? r86_gdi_track(gdi, GDI_BITMAP, color, 0) : NULL;
    if (!m || (color && !c)) {
        if (m) r86_gdi_forget(gdi, m);
#ifdef _WIN32
        if (mask) DeleteObject((HBITMAP)mask);
        if (color) DeleteObject((HBITMAP)color);
#endif
        return fail(gdi, NO_MEMORY);
    }
#ifndef _WIN32
    m->width = 32;
    m->height = color ? 32 : 64;
    m->bits = 1;
    m->stride = 4;
#endif
    for (unsigned i = 0; i < 3; ++i) r86_put_u32(out + 4*i, fields[i]);
    r86_put_u32(out + 12, m->id);
    r86_put_u32(out + 16, c ? c->id : 0);
    *value = 1;
    return 1;
}

static int icon_info(R86GdiBridge *gdi, uint32_t id, uint8_t *out, uint32_t *value)
{
    R86IconBridge *icons = gdi->window->icons;
    uintptr_t native;
    int cursor = r86_icons_host(icons, id, 1, &native);
    if (!id || (!cursor && !r86_icons_host(icons, id, 0, &native))) return fail(gdi, BAD_HANDLE);
#ifdef _WIN32
    ICONINFO info;
    if (!GetIconInfo((HICON)native, &info)) return fail(gdi, GetLastError());
    const uint32_t fields[] = {info.fIcon != 0, info.xHotspot, info.yHotspot};
    return pack_bitmaps(gdi, out, fields, (uintptr_t)info.hbmMask, (uintptr_t)info.hbmColor, value);
#else
    const uint32_t fields[] = {!cursor, 0, 0};
    return pack_bitmaps(gdi, out, fields, 1, 0, value);
#endif
}

static int icon_bitmap(R86GdiBridge *gdi, uint32_t id, uintptr_t *native)
{
    *native = 0;
    if (!id) return 1;
    const R86GdiObject *b = r86_gdi_find(gdi, id);
    if (!b || b->kind != GDI_BITMAP || (b->pixels_va && !r86_gdi_bitmap_pixels(gdi, b))) return 0;
    *native = b->native;
    return 1;
}

static int create_icon(R86GdiBridge *gdi, const uint8_t *data, uint32_t *value)
{
    R86IconBridge *icons = gdi->window->icons;
    uintptr_t mask, color;
    if (!icons || !icon_bitmap(gdi, pe_u32(data + 12), &mask) || !mask ||
        !icon_bitmap(gdi, pe_u32(data + 16), &color)) return fail(gdi, BAD_HANDLE);
    int cursor = !pe_u32(data);
    uintptr_t image = 0;
#ifdef _WIN32
    ICONINFO info = {!cursor, pe_u32(data + 4), pe_u32(data + 8), (HBITMAP)mask, (HBITMAP)color};
    image = (uintptr_t)CreateIconIndirect(&info);
    if (!image) return fail(gdi, GetLastError());
#endif
    *value = r86_icons_adopt(icons, image, cursor);
    if (*value) return 1;
#ifdef _WIN32
    if (cursor) DestroyCursor((HCURSOR)image);
    else DestroyIcon((HICON)image);
#endif
    return fail(gdi, NO_MEMORY);
}

int r86_gdi_icon(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a, uint32_t *value)
{
    int get = op == ICON_INFO;
    uint32_t va = a[get ? 1 : 0];
    uint8_t *info = r86_process_span(gdi->window->process, va, ICONINFO_BYTES, get);
    if (!info) { *value = va; return -1; }
    return get ? icon_info(gdi, a[0], info, value) : create_icon(gdi, info, value);
}
