/* GDI32 and USER32 paint operations. Only validated guest data and translated
 * drawing handles are used by the host, with no native handles in PE32 output. */
#include "window_gdi_internal.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>

typedef enum { BITMAP_NEW, PATTERN_BRUSH, SOLID_BRUSH, BRUSH_ORIGIN, PATTERN_BLT, FILL_RECT, PIXEL,
               BITMAP_BLT, STRETCH_BLT, PEN_NEW, MOVE_TO, LINE_TO, RECTANGLE, NEW_REGION, MERGE_REGION,
               CLIP_RECT, OUTPUT_TEXT_W, OUTPUT_TEXT_A, NEAREST_COLOR, FRAME_RECT, FOCUS_RECT } PaintOp;

static const struct { const char *name; unsigned words; PaintOp op; } paint_apis[] = {
    {"CreateBitmap", 5, BITMAP_NEW}, {"CreatePatternBrush", 1, PATTERN_BRUSH},
    {"CreateSolidBrush", 1, SOLID_BRUSH}, {"SetBrushOrgEx", 4, BRUSH_ORIGIN},
    {"PatBlt", 6, PATTERN_BLT}, {"FillRect", 3, FILL_RECT}, {"FrameRect", 3, FRAME_RECT},
    {"DrawFocusRect", 2, FOCUS_RECT}, {"GetPixel", 3, PIXEL},
    {"BitBlt", 9, BITMAP_BLT}, {"StretchBlt", 11, STRETCH_BLT}, {"CreatePen", 3, PEN_NEW},
    {"MoveToEx", 4, MOVE_TO}, {"LineTo", 3, LINE_TO}, {"Rectangle", 5, RECTANGLE},
    {"CreateRectRgn", 4, NEW_REGION}, {"CombineRgn", 4, MERGE_REGION}, {"IntersectClipRect", 5, CLIP_RECT},
    {"ExtTextOutW", 8, OUTPUT_TEXT_W}, {"ExtTextOutA", 8, OUTPUT_TEXT_A}, {"GetNearestColor", 2, NEAREST_COLOR}
};

typedef struct { uint32_t width, height, stride, depth, bytes; } BitmapLayout;

static int bitmap_layout(const uint32_t *a, BitmapLayout *out)
{
    uint32_t width = a[0], height = a[1], depth = a[3];
    if (width > INT32_MAX || height > INT32_MAX) return 0;
    if (!width || !height) {
        *out = (BitmapLayout){1, 1, 2, 1, 0}; /* Zero dimensions create an empty monochrome bitmap. */
        return 1;
    }
    if (a[2] != 1 || (depth != 1 && depth != 4 && depth != 8 && depth != 16 && depth != 24 && depth != 32))
        return 0;
    uint64_t stride = (((uint64_t)width * depth + 15) / 16) * 2;
    uint64_t bytes = stride * height;
    if (bytes > UINT32_MAX) return 0;
    *out = (BitmapLayout){width, height, (uint32_t)stride, depth, (uint32_t)bytes};
    return 1;
}

static uintptr_t bitmap_native(const BitmapLayout *layout, const uint8_t *input)
{
#ifdef _WIN32
    void *copy = input ? malloc(layout->bytes) : NULL;
    if (input && !copy) return 0;
    if (copy) memcpy(copy, input, layout->bytes);
    HBITMAP bitmap = CreateBitmap((int)layout->width, (int)layout->height, 1, layout->depth, copy);
    free(copy);
    return (uintptr_t)bitmap;
#else
    (void)layout; (void)input;
    return 1;
#endif
}

static int bitmap_new(R86GdiBridge *b, const uint32_t *a, uint32_t *value)
{
    BitmapLayout layout;
    if (!bitmap_layout(a, &layout)) return 1;
    const uint8_t *input = NULL;
    if (a[4] && layout.bytes) {
        input = r86_process_span(b->window->process, a[4], layout.bytes, 0);
        if (!input) { *value = a[4]; return -1; }
    }
    uintptr_t native = bitmap_native(&layout, input);
    R86GdiObject *bitmap = native ? r86_gdi_track(b, GDI_BITMAP, native, 0) : NULL;
    if (!bitmap) {
#ifdef _WIN32
        if (native) DeleteObject((HGDIOBJ)native);
#endif
        return 1;
    }
    bitmap->width = layout.width;
    bitmap->height = layout.height;
    bitmap->stride = layout.stride;
    bitmap->bits = layout.depth;
    *value = bitmap->id;
    return 1;
}

static uint32_t pattern_brush(R86GdiBridge *b, uint32_t id)
{
    R86GdiObject *bitmap = r86_gdi_find(b, id);
    if (!bitmap || (bitmap->kind != GDI_BITMAP && bitmap->kind != BORROWED)) return 0;
    if (bitmap->pixels_va && !r86_gdi_bitmap_pixels(b, bitmap)) return 0;
#ifdef _WIN32
    if (bitmap->kind == BORROWED && GetObjectType((HGDIOBJ)bitmap->native) != OBJ_BITMAP) return 0;
    uintptr_t brush = (uintptr_t)CreatePatternBrush((HBITMAP)bitmap->native);
#else
    uintptr_t brush = bitmap->kind == GDI_BITMAP;
#endif
    return r86_gdi_new_handle(b, GDI_BRUSH, brush, 0);
}

static uint32_t solid_brush(R86GdiBridge *b, uint32_t color)
{
#ifdef _WIN32
    uintptr_t brush = (uintptr_t)CreateSolidBrush(color);
#else
    (void)color;
    uintptr_t brush = 1;
#endif
    return r86_gdi_new_handle(b, GDI_BRUSH, brush, 0);
}

int r86_gdi_class_brush(const R86GdiBridge *b, uint32_t id, uintptr_t *native)
{
    if (id <= 31) { *native = id; return 1; } /* System colors are encoded as index + 1. */
    const R86GdiObject *brush = b ? r86_gdi_find(b, id) : NULL;
    if (!brush || brush->kind != BORROWED) return 0;
    /* USER32 owns class backgrounds. Shared stock brushes need no lifetime transfer. */
#ifdef _WIN32
    for (int i = WHITE_BRUSH; i <= NULL_BRUSH; ++i)
        if (brush->native == (uintptr_t)GetStockObject(i)) { *native = brush->native; return 1; }
    if (brush->native == (uintptr_t)GetStockObject(DC_BRUSH)) { *native = brush->native; return 1; }
    return 0;
#else
    if (brush->stock > 5 && brush->stock != 18) return 0;
    *native = 0;
    return 1;
#endif
}

static int set_origin(R86GdiBridge *b, R86GdiObject *dc, const uint32_t *a, uint32_t *value)
{
    uint8_t *out = a[3] ? r86_process_span(b->window->process, a[3], 8, 1) : NULL;
    if (a[3] && !out) { *value = a[3]; return -1; }
    uint32_t x, y;
#ifdef _WIN32
    POINT previous;
    if (!SetBrushOrgEx((HDC)dc->native, (int32_t)a[1], (int32_t)a[2], out ? &previous : NULL)) return 1;
    if (out) { x = (uint32_t)previous.x; y = (uint32_t)previous.y; }
    else x = y = 0;
#else
    x = dc->brush_x; y = dc->brush_y;
    dc->brush_x = a[1]; dc->brush_y = a[2];
#endif
    if (out) {
        r86_put_u32(out, x);
        r86_put_u32(out + 4, y);
    }
    *value = 1;
    return 1;
}

#ifdef _WIN32
static HBRUSH native_brush(R86GdiBridge *b, uint32_t id)
{
    /* FillRect also accepts a system color index plus one. */
    if (id >= 1 && id <= COLOR_MENUBAR + 1) return GetSysColorBrush((int)id - 1);
    R86GdiObject *brush = r86_gdi_find(b, id);
    if (brush && (brush->kind == GDI_BRUSH ||
        (brush->kind == BORROWED && GetObjectType((HGDIOBJ)brush->native) == OBJ_BRUSH)))
        return (HBRUSH)brush->native;
    return NULL;
}
#endif

static int brush_rect(R86GdiBridge *b, R86GdiObject *dc, PaintOp op, const uint32_t *a, uint32_t *value)
{
    const uint8_t *p = r86_process_span(b->window->process, a[1], 16, 0);
    if (!p) { *value = a[1]; return -1; }
#ifdef _WIN32
    RECT rect = {(int32_t)pe_u32(p), (int32_t)pe_u32(p + 4), (int32_t)pe_u32(p + 8), (int32_t)pe_u32(p + 12)};
    R86GdiObject *bitmap = r86_gdi_prepare_bitmap(b, dc);
    if (op == FOCUS_RECT) *value = DrawFocusRect((HDC)dc->native, &rect) != 0;
    else {
        HBRUSH brush = native_brush(b, a[2]);
        if (brush)
            *value = op == FRAME_RECT ? FrameRect((HDC)dc->native, &rect, brush) != 0
                                      : FillRect((HDC)dc->native, &rect, brush) != 0;
    }
    if (*value) r86_gdi_read_back(b, bitmap);
#else
    (void)dc;
    if (op == FRAME_RECT || op == FILL_RECT) {
        const R86GdiObject *brush = r86_gdi_find(b, a[2]);
        *value = (a[2] >= 1 && a[2] <= 31) || (brush && brush->kind == GDI_BRUSH);
    } else *value = 1;
#endif
    return 1;
}

static uint32_t bitmap_blt(R86GdiBridge *b, R86GdiObject *dest, const uint32_t *a, PaintOp op)
{
    const R86GdiObject *source = r86_gdi_dc(b, a[5]);
    if (!source) return 0;
#ifdef _WIN32
    r86_gdi_prepare_bitmap(b, source);
    R86GdiObject *bitmap = r86_gdi_prepare_bitmap(b, dest);
    BOOL ok = op == STRETCH_BLT
        ? StretchBlt((HDC)dest->native, (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], (int32_t)a[4],
                     (HDC)source->native, (int32_t)a[6], (int32_t)a[7], (int32_t)a[8], (int32_t)a[9], a[10])
        : BitBlt((HDC)dest->native, (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], (int32_t)a[4],
                 (HDC)source->native, (int32_t)a[6], (int32_t)a[7], a[8]);
    if (ok) r86_gdi_read_back(b, bitmap);
    return ok != 0;
#else
    (void)dest; (void)op;
    return 1;
#endif
}

static uint32_t create_pen(R86GdiBridge *b, const uint32_t *a)
{
    if (a[0] > 6 || a[1] > INT32_MAX) return 0;
#ifdef _WIN32
    uintptr_t pen = (uintptr_t)CreatePen((int)a[0], (int)a[1], a[2]);
#else
    uintptr_t pen = 1;
#endif
    return r86_gdi_new_handle(b, GDI_PEN, pen, 0);
}

static int move_to(R86GdiBridge *b, R86GdiObject *dc, const uint32_t *a, uint32_t *value)
{
    uint8_t *out = a[3] ? r86_process_span(b->window->process, a[3], 8, 1) : NULL;
    if (a[3] && !out) { *value = a[3]; return -1; }
#ifdef _WIN32
    POINT old;
    if (!MoveToEx((HDC)dc->native, (int32_t)a[1], (int32_t)a[2], out ? &old : NULL)) return 1;
    if (out) { r86_put_u32(out, (uint32_t)old.x); r86_put_u32(out + 4, (uint32_t)old.y); }
#else
    if (out) { r86_put_u32(out, dc->pen_x); r86_put_u32(out + 4, dc->pen_y); }
    dc->pen_x = a[1];
    dc->pen_y = a[2];
#endif
    *value = 1;
    return 1;
}

static uint32_t shape(R86GdiBridge *b, PaintOp op, R86GdiObject *dc, const uint32_t *a)
{
#ifdef _WIN32
    HDC native = (HDC)dc->native;
    R86GdiObject *bitmap = r86_gdi_prepare_bitmap(b, dc);
    BOOL ok = op == LINE_TO ? LineTo(native, (int32_t)a[1], (int32_t)a[2])
                            : Rectangle(native, (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], (int32_t)a[4]);
    if (ok) r86_gdi_read_back(b, bitmap);
    return ok != 0;
#else
    (void)b;
    if (op == LINE_TO) { dc->pen_x = a[1]; dc->pen_y = a[2]; }
    return 1;
#endif
}

static uint32_t region_call(R86GdiBridge *b, PaintOp op, const uint32_t *a)
{
    if (op == NEW_REGION) {
        uintptr_t native = 1;
#ifdef _WIN32
        native = (uintptr_t)CreateRectRgn((int)a[0], (int)a[1], (int)a[2], (int)a[3]);
#endif
        return r86_gdi_new_handle(b, GDI_REGION, native, 0);
    }
    if (a[3] < 1 || a[3] > 5) return 0;
    R86GdiObject *parts[3];
    unsigned count = a[3] == 5 ? 2 : 3; /* RGN_COPY ignores the second source. */
    for (unsigned i = 0; i < count; ++i) {
        parts[i] = r86_gdi_find(b, a[i]);
        if (!parts[i] || parts[i]->kind != GDI_REGION) return 0;
    }
#ifdef _WIN32
    return (uint32_t)CombineRgn((HRGN)parts[0]->native, (HRGN)parts[1]->native,
                               count == 3 ? (HRGN)parts[2]->native : NULL, (int)a[3]);
#else
    return 2; /* The headless backend tracks handles and assumes a simple region. */
#endif
}

static int paint(R86GdiBridge *b, PaintOp op, const uint32_t *a, uint32_t *value)
{
    *value = op == PIXEL || op == NEAREST_COLOR ? UINT32_MAX : 0;
    if (op == BITMAP_NEW) return bitmap_new(b, a, value);
    if (op == PATTERN_BRUSH) { *value = pattern_brush(b, a[0]); return 1; }
    if (op == SOLID_BRUSH) { *value = solid_brush(b, a[0]); return 1; }
    if (op == PEN_NEW) { *value = create_pen(b, a); return 1; }
    if (op == NEW_REGION || op == MERGE_REGION) { *value = region_call(b, op, a); return 1; }
    R86GdiObject *dc = r86_gdi_dc(b, a[0]);
    if (!dc) return 1;
    if (op == NEAREST_COLOR) {
#ifdef _WIN32
        *value = GetNearestColor((HDC)dc->native, a[1]);
#else
        *value = a[1] & UINT32_C(0xffffff);
#endif
        return 1;
    }
    if (op == BRUSH_ORIGIN) return set_origin(b, dc, a, value);
    if (op == FILL_RECT || op == FRAME_RECT || op == FOCUS_RECT) return brush_rect(b, dc, op, a, value);
    if (op == BITMAP_BLT || op == STRETCH_BLT) { *value = bitmap_blt(b, dc, a, op); return 1; }
    if (op == MOVE_TO) return move_to(b, dc, a, value);
    if (op == LINE_TO || op == RECTANGLE) { *value = shape(b, op, dc, a); return 1; }
    if (op == OUTPUT_TEXT_W || op == OUTPUT_TEXT_A)
        return r86_gdi_output_text(b, dc, op == OUTPUT_TEXT_W, a, value);
    if (op == CLIP_RECT) {
#ifdef _WIN32
        *value = (uint32_t)IntersectClipRect((HDC)dc->native, (int)a[1], (int)a[2], (int)a[3], (int)a[4]);
#else
        *value = (int32_t)a[1] < (int32_t)a[3] && (int32_t)a[2] < (int32_t)a[4] ? 2 : 1;
#endif
        return 1;
    }
#ifdef _WIN32
    R86GdiObject *bitmap = r86_gdi_prepare_bitmap(b, dc);
    if (op == PIXEL) *value = GetPixel((HDC)dc->native, (int32_t)a[1], (int32_t)a[2]);
    else {
        *value = PatBlt((HDC)dc->native, (int32_t)a[1], (int32_t)a[2], (int32_t)a[3], (int32_t)a[4], a[5]) != 0;
        if (*value) r86_gdi_read_back(b, bitmap);
    }
#endif
    return 1;
}

int r86_gdi_paint(R86GdiBridge *b, const R86ProcessImport *symbol, uint32_t va,
                   uint32_t *argc, uint32_t *value)
{
    for (unsigned i = 0; i < sizeof paint_apis / sizeof paint_apis[0]; ++i) {
        if (strcmp(symbol->name, paint_apis[i].name)) continue;
        PaintOp op = paint_apis[i].op;
        const char *dll = op == FILL_RECT || op == FRAME_RECT || op == FOCUS_RECT ? "USER32.dll" : "GDI32.dll";
        if (!r86_same_dll(symbol->dll, dll)) return 0;
        unsigned words = paint_apis[i].words;
        const uint8_t *frame = r86_process_span(b->window->process, va, 4 * words, 0);
        if (*argc < words || !frame) { *value = va; return -1; }
        uint32_t args[11];
        for (unsigned j = 0; j < words; ++j) args[j] = pe_u32(frame + 4 * j);
        *argc = words;
        return paint(b, op, args, value);
    }
    return 0;
}
