#ifndef RIFT86_WINDOW_GDI_INTERNAL_H
#define RIFT86_WINDOW_GDI_INTERNAL_H
#include "window_gdi.h"
#include "window_internal.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

typedef enum { MEMORY_DC, WINDOW_DC, FONT, GDI_BITMAP, GDI_BRUSH, GDI_PEN, IMAGE_LIST, BORROWED, GDI_REGION } R86GdiKind;
typedef struct {
    uint32_t width, height, stride, depth, offset;
} R86BitmapInfo;
struct R86GdiObject {
    R86GdiObject *next;
    uintptr_t native, owner;
    void *native_pixels;
    R86Section *section;
    struct R86PaintSession *paint;
    uint32_t id;
    R86GdiKind kind;
    uint32_t width, height, stride, bits, count, pixels_va;
    uint32_t selected_bitmap;
#ifndef _WIN32
    uint32_t font_height, stock, selected_font, text_align, text_color, background_color, background_mode, map_mode;
    uint32_t selected_brush, brush_x, brush_y;
    uint32_t selected_pen, pen_x, pen_y, layout;
#endif
};

typedef enum {
    GET_DC, GET_WINDOW_DC, RELEASE_DC, CREATE_DC, DELETE_DC, CREATE_BITMAP, CREATE_FONT_A, CREATE_FONT_W,
    DEVICE_CAPS, STOCK, SELECT, DELETE_OBJECT, FONT_METRICS, TEXT_SIZE_A, TEXT_SIZE_W, TEXT_EXTENT_A, TEXT_EXTENT_W, TEXT_ALIGN, TEXT_COLOR, BACKGROUND_COLOR, BACKGROUND_MODE,
    MAP_MODE, SET_LAYOUT, ENUM_FONT, LOAD_BITMAP, LOAD_BITMAP_RESOURCE, COPY_BITMAP, OBJECT_INFO,
    CREATE_LIST, ADD_LIST_MASKED, DESTROY_LIST, DRAW_TEXT, CREATE_DIB, ICON_INFO, CREATE_ICON_INDIRECT
} R86GdiOp;

R86GdiObject *r86_gdi_find(const R86GdiBridge *gdi, uint32_t id);
R86GdiObject *r86_gdi_dc(const R86GdiBridge *gdi, uint32_t id);
R86GdiObject *r86_gdi_track(R86GdiBridge *gdi, R86GdiKind kind, uintptr_t native, uintptr_t owner);
uint32_t r86_gdi_new_handle(R86GdiBridge *gdi, R86GdiKind kind, uintptr_t native, uintptr_t owner);
void r86_gdi_forget(R86GdiBridge *gdi, R86GdiObject *object);
void r86_gdi_forget_dc(R86GdiBridge *gdi, R86GdiObject *object);
int r86_gdi_end_paint(R86Window *window, R86GdiObject *dc);
int r86_gdi_window_paint(R86GdiBridge *gdi, const char *name, uint32_t va,
                          uint32_t *argc, uint32_t *value);
const uint8_t *r86_gdi_bitmap_pixels(R86GdiBridge *gdi, const R86GdiObject *bitmap);
R86GdiObject *r86_gdi_prepare_bitmap(R86GdiBridge *gdi, const R86GdiObject *dc);
void r86_gdi_read_back(R86GdiBridge *gdi, const R86GdiObject *bitmap);
int r86_gdi_bitmap_info(const uint8_t *data, uint32_t size, int top_down, R86BitmapInfo *out);
int r86_gdi_create_dib(R86GdiBridge *gdi, const uint32_t *a, uint32_t *value);
int r86_gdi_paint(R86GdiBridge *gdi, const R86ProcessImport *symbol, uint32_t va,
                   uint32_t *argc, uint32_t *value);
int r86_gdi_images(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a, uint32_t *value);
int r86_gdi_icon(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a, uint32_t *value);
int r86_gdi_enum_fonts(R86GdiBridge *gdi, const uint32_t *a, uint32_t *value);
int r86_gdi_font(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a, uint32_t *value);
int r86_gdi_output_text(R86GdiBridge *gdi, R86GdiObject *dc, int wide, const uint32_t *a, uint32_t *value);
#endif
