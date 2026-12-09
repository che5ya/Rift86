#include "window_gdi_internal.h"
#include "pe_bytes.h"
#include "pe_resources.h"

#include <string.h>
#ifdef _WIN32
#include <commctrl.h>
#endif

enum { DIB_HEADER = 40, GUEST_BITMAP_BYTES = 24 };

typedef struct {
    uint32_t width, height, stride, depth, offset;
} BitmapInfo;

static int bitmap_info(const uint8_t *data, uint32_t size, BitmapInfo *out)
{
    if (size < DIB_HEADER || pe_u32(data) != DIB_HEADER || pe_u16(data + 12) != 1 ||
        pe_u32(data + 16)) return 0; /* Uncompressed BITMAPINFOHEADER only. */
    uint32_t width = pe_u32(data + 4), height = pe_u32(data + 8), depth = pe_u16(data + 14);
    if (!width || width > 16384 || !height || height > 16384) return 0;
    if (depth != 1 && depth != 4 && depth != 8 && depth != 16 && depth != 24 && depth != 32) return 0;
    uint32_t colors = pe_u32(data + 32);
    if (depth <= 8 && !colors) colors = 1u << depth;
    if (colors > 256 || (depth <= 8 && colors > (1u << depth))) return 0;
    uint32_t offset = DIB_HEADER + 4 * colors;
    uint32_t stride = ((width * depth + 31) / 32) * 4;
    if (offset > size || height > (size - offset) / stride) return 0;
    *out = (BitmapInfo){width, height, stride, depth, offset};
    return 1;
}

static uint32_t save_bitmap(R86GdiBridge *gdi, uintptr_t native, void *native_pixels,
                             const BitmapInfo *info, const uint8_t *source)
{
    R86Process *p = gdi->window->process;
    uint32_t bytes = info->height * info->stride;
    uint32_t address = native ? r86_process_alloc_local(p, bytes) : 0;
    R86GdiObject *object = address ? r86_gdi_track(gdi, GDI_BITMAP, native, 0) : NULL;
    if (!object) {
        r86_process_free_local(p, address);
#ifdef _WIN32
        if (native) DeleteObject((HGDIOBJ)native);
#endif
        return 0;
    }
    object->width = info->width;
    object->height = info->height;
    object->stride = info->stride;
    object->bits = info->depth;
    object->pixels_va = address;
    object->native_pixels = native_pixels;
    memcpy(r86_process_span(p, address, bytes, 1), source, bytes);
    return object->id;
}

/* Guest edits are authoritative for the DIBs exposed by these resource APIs.
 * Copy the checked buffer before passing a bitmap to a native consumer. */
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

static const uint8_t *bitmap_resource(const R86PeImage *image, uint32_t id, BitmapInfo *info)
{
    if (id > UINT16_MAX) return NULL;
    uint16_t language = 0x0409;
#ifdef _WIN32
    language = GetThreadUILanguage();
#endif
    R86PeResource resource;
    if (r86_pe_resource(image, 2, (uint16_t)id, language, &resource)) return NULL;
    const uint8_t *data = image->bytes + resource.data_rva;
    return bitmap_info(data, resource.size, info) ? data : NULL;
}

static uint32_t load_bitmap(R86GdiBridge *gdi, const uint32_t *a)
{
    const R86PeImage *image = gdi->window->image;
    const uint32_t accepted_flags = 0x2000; /* LR_CREATEDIBSECTION */
    if (a[0] != image->base || a[2] || a[3] || a[4] || a[5] != accepted_flags) return 0;
    BitmapInfo info;
    const uint8_t *data = bitmap_resource(image, a[1], &info);
    if (!data) return 0;
    uintptr_t bitmap = 1;
    void *pixels = NULL;
#ifdef _WIN32
    struct { BITMAPINFOHEADER header; RGBQUAD palette[256]; } native;
    memcpy(&native, data, info.offset);
    native.header.biSizeImage = info.stride * info.height;
    bitmap = (uintptr_t)CreateDIBSection(NULL, (const BITMAPINFO *)&native, DIB_RGB_COLORS, &pixels, NULL, 0);
    if (bitmap) memcpy(pixels, data + info.offset, native.header.biSizeImage);
#endif
    return save_bitmap(gdi, bitmap, pixels, &info, data + info.offset);
}

static uint32_t load_ddb(R86GdiBridge *gdi, const uint32_t *a)
{
    const R86PeImage *image = gdi->window->image;
    BitmapInfo info;
    const uint8_t *data = a[0] == image->base ? bitmap_resource(image, a[1], &info) : NULL;
    if (!data) return 0;
    uintptr_t native = 1;
#ifdef _WIN32
    struct { BITMAPINFOHEADER header; RGBQUAD palette[256]; } format;
    memcpy(&format, data, info.offset);
    format.header.biSizeImage = info.stride * info.height;
    HDC dc = GetDC(NULL);
    if (!dc) return 0;
    native = (uintptr_t)CreateDIBitmap(dc, &format.header, CBM_INIT, data + info.offset,
                                       (const BITMAPINFO *)&format, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
#endif
    uint32_t handle = r86_gdi_new_handle(gdi, GDI_BITMAP, native, 0);
    R86GdiObject *bitmap = r86_gdi_find(gdi, handle);
    if (bitmap) {
        bitmap->width = info.width;
        bitmap->height = info.height;
        bitmap->stride = info.stride;
        bitmap->bits = info.depth;
    }
    return handle;
}

static uint32_t copy_bitmap(R86GdiBridge *gdi, const uint32_t *a)
{
    R86GdiObject *original = r86_gdi_find(gdi, a[0]);
    if (!original || original->kind != GDI_BITMAP || !original->width ||
        a[1] || a[2] || a[3] || a[4] != 0x2000) return 0;
    const uint8_t *source = r86_gdi_bitmap_pixels(gdi, original);
    if (!source) return 0;
    const BitmapInfo info = {original->width, original->height, original->stride, original->bits, 0};
    void *pixels = NULL;
#ifdef _WIN32
    uintptr_t copy = (uintptr_t)CopyImage((HANDLE)original->native, IMAGE_BITMAP, 0, 0, a[4]);
    DIBSECTION dib;
    if (copy && GetObjectW((HANDLE)copy, sizeof dib, &dib) == sizeof dib &&
        (uint32_t)dib.dsBm.bmWidthBytes == info.stride && (uint32_t)dib.dsBm.bmHeight == info.height)
        pixels = dib.dsBm.bmBits;
    if (copy && !pixels) { DeleteObject((HGDIOBJ)copy); return 0; }
#else
    uintptr_t copy = 1;
#endif
    return save_bitmap(gdi, copy, pixels, &info, source);
}

static int object_info(R86GdiBridge *gdi, const uint32_t *a, uint32_t *value)
{
    R86GdiObject *bitmap = r86_gdi_find(gdi, a[0]);
    if (!bitmap || bitmap->kind != GDI_BITMAP) return 1;
    if (!a[2]) { *value = GUEST_BITMAP_BYTES; return 1; }
    if (a[1] < GUEST_BITMAP_BYTES) return 1;
    uint8_t *out = r86_process_span(gdi->window->process, a[2], GUEST_BITMAP_BYTES, 1);
    if (!out) { *value = a[2]; return -1; }
    uint32_t width = bitmap->width, height = bitmap->height, stride = bitmap->stride;
    uint32_t planes = 1, bits = bitmap->bits;
#ifdef _WIN32
    BITMAP native;
    if (!GetObjectW((HGDIOBJ)bitmap->native, sizeof native, &native)) return 1;
    width = (uint32_t)native.bmWidth; height = (uint32_t)native.bmHeight;
    stride = (uint32_t)native.bmWidthBytes; planes = native.bmPlanes; bits = native.bmBitsPixel;
#endif
    memset(out, 0, GUEST_BITMAP_BYTES);
    r86_put_u32(out + 4, width);
    r86_put_u32(out + 8, height);
    r86_put_u32(out + 12, stride);
    r86_put_u32(out + 16, planes | (bits << 16));
    r86_put_u32(out + 20, bitmap->pixels_va);
    *value = GUEST_BITMAP_BYTES;
    return 1;
}

int r86_gdi_image_handle(const R86GdiBridge *gdi, uint32_t id, uintptr_t *native)
{
    *native = 0;
    if (!id) return 1;
    const R86GdiObject *object = gdi ? r86_gdi_find(gdi, id) : NULL;
    if (!object || object->kind != IMAGE_LIST) return 0;
    *native = object->native;
    return 1;
}

static uint32_t create_list(R86GdiBridge *gdi, const uint32_t *a)
{
    if (!a[0] || !a[1] || a[0] > 4096 || a[1] > 4096 || a[3] > 4096 || a[4] > 4096) return 0;
    uintptr_t list = 1;
#ifdef _WIN32
    list = (uintptr_t)ImageList_Create((int)a[0], (int)a[1], a[2], (int)a[3], (int)a[4]);
#endif
    R86GdiObject *object = list ? r86_gdi_track(gdi, IMAGE_LIST, list, 0) : NULL;
    if (!object) {
#ifdef _WIN32
        if (list) ImageList_Destroy((HIMAGELIST)list);
#endif
        return 0;
    }
    object->width = a[0]; object->height = a[1];
    return object->id;
}

static uint32_t add_masked(R86GdiBridge *gdi, R86GdiObject *list, const uint32_t *a)
{
    R86GdiObject *bitmap = r86_gdi_find(gdi, a[1]);
    if (!bitmap || bitmap->kind != GDI_BITMAP) return UINT32_MAX;
    if (bitmap->pixels_va && !r86_gdi_bitmap_pixels(gdi, bitmap)) return UINT32_MAX;
#ifdef _WIN32
    return (uint32_t)ImageList_AddMasked((HIMAGELIST)list->native, (HBITMAP)bitmap->native, a[2]);
#else
    uint32_t count = bitmap->width / list->width;
    if (!count || list->count > INT32_MAX - count) return UINT32_MAX;
    list->count += count;
    return list->count - count;
#endif
}

/* Toolbars hold references to lists they do not own. Keep a list live until
 * every attached toolbar replaces it or its native HWND is destroyed. */
static int list_attached(R86GdiBridge *gdi, uint32_t id)
{
    R86WindowObjects *objects = gdi->window->objects;
    if (!objects) return 0;
    for (unsigned i = 0; i < R86_WINDOWS; ++i) {
        R86Window *w = objects->windows + i;
        if (!r86_window_host_live(&w->host)) continue;
        for (unsigned slot = 0; slot < 3; ++slot)
            if (w->control_images[slot] == id) return 1;
    }
    return 0;
}

int r86_gdi_images(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a, uint32_t *value)
{
    *value = 0;
    switch (op) {
    case LOAD_BITMAP: *value = load_bitmap(gdi, a); return 1;
    case LOAD_BITMAP_RESOURCE: *value = load_ddb(gdi, a); return 1;
    case COPY_BITMAP: *value = copy_bitmap(gdi, a); return 1;
    case OBJECT_INFO: return object_info(gdi, a, value);
    case CREATE_LIST: *value = create_list(gdi, a); return 1;
    default: break;
    }
    R86GdiObject *list = r86_gdi_find(gdi, a[0]);
    if (op == ADD_LIST_MASKED) {
        *value = list && list->kind == IMAGE_LIST ? add_masked(gdi, list, a) : UINT32_MAX;
    } else if (list && list->kind == IMAGE_LIST && !list_attached(gdi, list->id)) {
#ifdef _WIN32
        if (!ImageList_Destroy((HIMAGELIST)list->native)) return 1;
#endif
        r86_gdi_forget(gdi, list);
        *value = 1;
    }
    return 1;
}
