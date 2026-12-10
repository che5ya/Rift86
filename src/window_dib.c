/* Validate packed bitmap information and marshal DIB storage across GDI. */
#include "window_gdi_internal.h"
#include "pe_bytes.h"

#include <string.h>

enum { DIB_HEADER = 40 };

int r86_gdi_bitmap_info(const uint8_t *data, uint32_t size, int top_down, R86BitmapInfo *out)
{
    if (size < DIB_HEADER || pe_u32(data) != DIB_HEADER || pe_u16(data + 12) != 1 ||
        pe_u32(data + 16)) return 0; /* Uncompressed BITMAPINFOHEADER only. */
    uint32_t width = pe_u32(data + 4), height = pe_u32(data + 8), depth = pe_u16(data + 14);
    if (top_down && (int32_t)height < 0) height = 0u - height;
    if (!width || width > 16384 || !height || height > 16384) return 0;
    if (depth != 1 && depth != 4 && depth != 8 && depth != 16 && depth != 24 && depth != 32) return 0;
    uint32_t colors = pe_u32(data + 32);
    if (depth <= 8 && !colors) colors = 1u << depth;
    if (colors > 256 || (depth <= 8 && colors > (1u << depth))) return 0;
    uint32_t offset = DIB_HEADER + 4 * colors;
    uint32_t stride = ((width * depth + 31) / 32) * 4;
    if (offset > size) return 0;
    *out = (R86BitmapInfo){width, height, stride, depth, offset};
    return 1;
}

/* Copy guest edits into the native bitmap before a GDI consumer reads it. */
const uint8_t *r86_gdi_bitmap_pixels(R86GdiBridge *gdi, const R86GdiObject *bitmap)
{
    size_t bytes = (size_t)bitmap->height * bitmap->stride;
    const uint8_t *guest = r86_process_span(gdi->window->process, bitmap->pixels_va, bytes, 0);
    if (guest && bitmap->native_pixels) {
#ifdef _WIN32
        GdiFlush();
#endif
        memcpy(bitmap->native_pixels, guest, bytes);
    }
    return guest;
}

R86GdiObject *r86_gdi_prepare_bitmap(R86GdiBridge *gdi, const R86GdiObject *dc)
{
    if (!dc->selected_bitmap) return NULL;
    R86GdiObject *bitmap = r86_gdi_find(gdi, dc->selected_bitmap);
    if (!bitmap || !bitmap->native_pixels || !bitmap->pixels_va) return NULL;
    return r86_gdi_bitmap_pixels(gdi, bitmap) ? bitmap : NULL;
}

void r86_gdi_read_back(R86GdiBridge *gdi, const R86GdiObject *bitmap)
{
    if (!bitmap) return;
    size_t bytes = (size_t)bitmap->height * bitmap->stride;
    uint8_t *out = r86_process_span(gdi->window->process, bitmap->pixels_va, bytes, 1);
#ifdef _WIN32
    if (out && GdiFlush()) memcpy(out, bitmap->native_pixels, bytes);
#else
    (void)out;
#endif
}

static int dib_input(R86Process *p, uint32_t va, R86BitmapInfo *info, uint32_t *value)
{
    const uint8_t *header = r86_process_span(p, va, DIB_HEADER, 0);
    if (!header) { *value = va; return -1; }
    if (!r86_gdi_bitmap_info(header, DIB_HEADER + 4 * 256, 1, info)) return 0;
    if (!r86_process_span(p, va, info->offset, 0)) { *value = va; return -1; }
    return 1;
}

static R86GdiObject *make_dib(R86GdiBridge *gdi, R86GdiObject *dc, const uint8_t *input,
                             const R86BitmapInfo *info)
{
    uintptr_t native = 1;
    void *pixels = NULL;
#ifdef _WIN32
    struct { BITMAPINFOHEADER header; RGBQUAD palette[256]; } format;
    memcpy(&format, input, info->offset);
    format.header.biSizeImage = info->height * info->stride;
    native = (uintptr_t)CreateDIBSection(dc ? (HDC)dc->native : NULL, (const BITMAPINFO *)&format,
                                       DIB_RGB_COLORS, &pixels, NULL, 0);
#else
    (void)dc; (void)input;
#endif
    uint32_t id = r86_gdi_new_handle(gdi, GDI_BITMAP, native, 0);
    R86GdiObject *bitmap = r86_gdi_find(gdi, id);
    if (!bitmap) return NULL;
    bitmap->width = info->width;
    bitmap->height = info->height;
    bitmap->stride = info->stride;
    bitmap->bits = info->depth;
    bitmap->native_pixels = pixels;
    return bitmap;
}

int r86_gdi_create_dib(R86GdiBridge *gdi, const uint32_t *a, uint32_t *value)
{
    R86Process *p = gdi->window->process;
    uint8_t *out = r86_process_span(p, a[3], 4, 1);
    if (!out) { *value = a[3]; return -1; }
    R86GdiObject *dc = a[0] ? r86_gdi_dc(gdi, a[0]) : NULL;
    R86BitmapInfo info;
    int valid = dib_input(p, a[1], &info, value);
    if (valid < 0) return -1;
    if (!valid || (a[0] && !dc) || a[2] || (a[4] && (a[5] & 3))) {
        r86_put_u32(out, 0);
        return 1;
    }
    uint32_t address = 0, bytes = info.height * info.stride;
    R86Section *section = a[4] ? r86_mapping_pin(gdi->mapping, a[4], a[5], bytes, &address) : NULL;
    if (!a[4]) address = r86_process_alloc_local(p, bytes);
    R86GdiObject *bitmap = address ? make_dib(gdi, dc, r86_process_span(p, a[1], info.offset, 0), &info) : NULL;
    if (!bitmap) {
        if (section) r86_mapping_unpin(gdi->mapping, section);
        else r86_process_free_local(p, address);
        r86_put_u32(out, 0);
        return 1;
    }
    if (!section) memset(r86_process_span(p, address, bytes, 1), 0, bytes);
    bitmap->section = section;
    bitmap->pixels_va = address;
    r86_put_u32(out, address);
    *value = bitmap->id;
    return 1;
}
