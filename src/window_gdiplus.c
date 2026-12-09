/* Translate the GDI+ flat drawing ABI to the system DLL without exposing
 * host handles or native pointer-sized structures to the PE32 program. */
#include "gdiplus_internal.h"

#ifdef _WIN32
#include "window_gdi_internal.h"
#include "window_internal.h"
#include <stdlib.h>
#include <string.h>

typedef enum { NO_DEVICE, GDIP_IMAGE, GDIP_DC, GDIP_WINDOW } GdipSource;
typedef enum {
    BITMAP_NEW, GRAPHICS_IMAGE, GRAPHICS_DC, GRAPHICS_WINDOW, BRUSH_NEW,
    GDIP_SIZE, PIXEL, GDIP_DELETE, FILL_INT, FILL_REAL, CLIP, CLEAR, TRANSLATE, GRAPHICS_MODE, BRUSH_COLOR, RESET
} GdipOp;
typedef struct { const char *name; GdipOp op; GdipKind kind; unsigned words; } DrawingApi;

struct R86GdipObject {
    R86GdipObject *next;
    void *native;
    uint32_t id, owner;
    GdipKind kind;
    GdipSource source;
};

static const DrawingApi drawing[] = {
    {"GdipCreateBitmapFromScan0", BITMAP_NEW, GDIP_BITMAP, 6},
    {"GdipGetImageGraphicsContext", GRAPHICS_IMAGE, GDIP_GRAPHICS, 2},
    {"GdipCreateFromHDC", GRAPHICS_DC, GDIP_GRAPHICS, 2},
    {"GdipCreateFromHWND", GRAPHICS_WINDOW, GDIP_GRAPHICS, 2},
    {"GdipCreateSolidFill", BRUSH_NEW, GDIP_BRUSH, 2},
    {"GdipGetImageWidth", GDIP_SIZE, GDIP_BITMAP, 2},
    {"GdipGetImageHeight", GDIP_SIZE, GDIP_BITMAP, 2},
    {"GdipBitmapGetPixel", PIXEL, GDIP_BITMAP, 4},
    {"GdipDisposeImage", GDIP_DELETE, GDIP_BITMAP, 1},
    {"GdipDeleteGraphics", GDIP_DELETE, GDIP_GRAPHICS, 1},
    {"GdipDeleteBrush", GDIP_DELETE, GDIP_BRUSH, 1},
    {"GdipFillRectangleI", FILL_INT, GDIP_GRAPHICS, 6},
    {"GdipFillRectangle", FILL_REAL, GDIP_GRAPHICS, 6},
    {"GdipSetClipRectI", CLIP, GDIP_GRAPHICS, 6},
    {"GdipGraphicsClear", CLEAR, GDIP_GRAPHICS, 2},
    {"GdipSetSolidFillColor", BRUSH_COLOR, GDIP_BRUSH, 2},
    {"GdipSetCompositingMode", GRAPHICS_MODE, GDIP_GRAPHICS, 2},
    {"GdipSetCompositingQuality", GRAPHICS_MODE, GDIP_GRAPHICS, 2},
    {"GdipSetInterpolationMode", GRAPHICS_MODE, GDIP_GRAPHICS, 2},
    {"GdipSetPageUnit", GRAPHICS_MODE, GDIP_GRAPHICS, 2},
    {"GdipSetSmoothingMode", GRAPHICS_MODE, GDIP_GRAPHICS, 2},
    {"GdipSetTextRenderingHint", GRAPHICS_MODE, GDIP_GRAPHICS, 2},
    {"GdipResetWorldTransform", RESET, GDIP_GRAPHICS, 1},
    {"GdipTranslateWorldTransform", TRANSLATE, GDIP_GRAPHICS, 4},
};

static R86GdipObject **object_slot(R86GdiPlus *b, uint32_t id)
{
    R86GdipObject **slot = &b->objects;
    while (*slot && (*slot)->id != id) slot = &(*slot)->next;
    return slot;
}

static R86GdipObject *object(R86GdiPlus *b, uint32_t id, GdipKind kind)
{
    R86GdipObject *o = *object_slot(b, id);
    if (!o || o->kind != kind) return NULL;
    if (o->source == GDIP_DC && !r86_gdi_dc(b->gdi, o->owner)) return NULL;
    if (o->source == GDIP_WINDOW && !r86_window_lookup(b->gdi->window, o->owner)) return NULL;
    return o;
}

void *r86_gdiplus_native(R86GdiPlus *b, uint32_t id, GdipKind kind)
{
    R86GdipObject *o = object(b, id, kind);
    return o ? o->native : NULL;
}

static int release(R86GdiPlus *b, R86GdipObject *o)
{
    static const char *const names[] = {"GdipDisposeImage", "GdipDeleteGraphics", "GdipDeleteBrush",
        "GdipDeletePath", "GdipDeletePathIter", "GdipDeletePen"};
    typedef int (WINAPI *Delete)(void *);
    Delete destroy = GDIP_PROC(b, Delete, names[o->kind]);
    return destroy ? destroy(o->native) : GDIP_NOT_IMPLEMENTED;
}

int r86_gdiplus_publish(R86GdipCall *c, GdipKind kind, void *native, uint8_t *out)
{
    R86GdipObject *o = calloc(1, sizeof *o);
    uint32_t id = o ? r86_gdiplus_new_id(c->bridge) : 0;
    if (!id) {
        R86GdipObject created = {.native = native, .kind = kind};
        release(c->bridge, &created);
        free(o);
        return r86_gdiplus_return(c, GDIP_OUT_OF_MEMORY);
    }
    *o = (R86GdipObject){.next = c->bridge->objects, .native = native, .kind = kind, .id = id};
    c->bridge->objects = o;
    r86_put_u32(out, id);
    return r86_gdiplus_return(c, GDIP_OK);
}

void r86_gdiplus_dispose_objects(R86GdiPlus *b)
{
    while (b->objects) {
        R86GdipObject *o = b->objects;
        b->objects = o->next;
        release(b, o);
        free(o);
    }
}

static int new_bitmap(R86GdipCall *c, void **out)
{
    typedef int (WINAPI *Create)(int, int, int, int, BYTE *, void **);
    R86GdiPlus *b = c->bridge;
    if (c->a[4]) return GDIP_NOT_IMPLEMENTED; /* Guest backing stores need lifetime and stride tracking. */
    Create create = GDIP_PROC(b, Create, "GdipCreateBitmapFromScan0");
    return create ? create((int)c->a[0], (int)c->a[1], (int)c->a[2], (int)c->a[3], NULL, out)
                  : GDIP_NOT_IMPLEMENTED;
}

static int new_graphics(R86GdipCall *c, const DrawingApi *api, R86GdipObject *o)
{
    typedef int (WINAPI *Create)(void *, void **);
    R86GdiPlus *b = c->bridge;
    void *input;
    switch (api->op) {
    case GRAPHICS_IMAGE: {
        R86GdipObject *bitmap = object(b, c->a[0], GDIP_BITMAP);
        input = bitmap ? bitmap->native : NULL;
        o->source = GDIP_IMAGE;
        break;
    }
    case GRAPHICS_DC: {
        const R86GdiObject *dc = r86_gdi_dc(b->gdi, c->a[0]);
        input = dc ? (void *)dc->native : NULL;
        o->source = GDIP_DC;
        break;
    }
    default: {
        const R86Window *window = r86_window_lookup(b->gdi->window, c->a[0]);
        input = window ? window->host.window : NULL;
        o->source = GDIP_WINDOW;
        break;
    }
    }
    if (!input) return GDIP_INVALID_PARAMETER;
    o->owner = c->a[0];
    Create create = GDIP_PROC(b, Create, api->name);
    return create ? create(input, &o->native) : GDIP_NOT_IMPLEMENTED;
}

static int create_object(R86GdipCall *c, const DrawingApi *api)
{
    R86GdiPlus *b = c->bridge;
    uint32_t va = c->a[api->words - 1];
    if (!va) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    uint8_t *out = r86_process_span(b->platform->process, va, 4, 1);
    if (!out) return r86_gdiplus_fault(c, va);
    R86GdipObject *o = calloc(1, sizeof *o);
    if (!o) return r86_gdiplus_return(c, GDIP_OUT_OF_MEMORY);
    o->id = r86_gdiplus_new_id(b);
    o->kind = api->kind;
    int status = GDIP_OUT_OF_MEMORY;
    if (o->id) {
        if (o->kind == GDIP_BITMAP) status = new_bitmap(c, &o->native);
        else if (o->kind == GDIP_GRAPHICS) status = new_graphics(c, api, o);
        else {
            typedef int (WINAPI *Create)(UINT32, void **);
            Create create = GDIP_PROC(b, Create, api->name);
            status = create ? create(c->a[0], &o->native) : GDIP_NOT_IMPLEMENTED;
        }
    }
    if (status == GDIP_OK) {
        o->next = b->objects;
        b->objects = o;
        r86_put_u32(out, o->id);
    } else free(o);
    return r86_gdiplus_return(c, status);
}

int r86_gdiplus_delete(R86GdipCall *c, GdipKind kind)
{
    R86GdiPlus *b = c->bridge;
    R86GdipObject **slot = object_slot(b, c->a[0]), *o = *slot;
    if (!o || o->kind != kind) return GDIP_INVALID_PARAMETER;
    for (R86GdipObject *g = b->objects; g; g = g->next)
        if (g->source == GDIP_IMAGE && g->owner == o->id) return GDIP_OBJECT_BUSY;
    int status = release(b, o);
    if (status == GDIP_OK) {
        *slot = o->next;
        free(o);
    }
    return status;
}

static int query(R86GdipCall *c, const DrawingApi *api, void *o)
{
    R86GdiPlus *b = c->bridge;
    uint32_t va = c->a[api->words - 1];
    if (!va) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    uint8_t *out = r86_process_span(b->platform->process, va, 4, 1);
    if (!out) return r86_gdiplus_fault(c, va);
    UINT32 result;
    int status;
    if (api->op == PIXEL) {
        typedef int (WINAPI *Pixel)(void *, int, int, UINT32 *);
        Pixel pixel = GDIP_PROC(b, Pixel, api->name);
        status = pixel ? pixel(o, (int)c->a[1], (int)c->a[2], &result) : GDIP_NOT_IMPLEMENTED;
    } else {
        typedef int (WINAPI *Size)(void *, UINT32 *);
        Size size = GDIP_PROC(b, Size, api->name);
        status = size ? size(o, &result) : GDIP_NOT_IMPLEMENTED;
    }
    if (status == GDIP_OK) r86_put_u32(out, result);
    return r86_gdiplus_return(c, status);
}

static int fill(R86GdipCall *c, const DrawingApi *api, void *graphics)
{
    const uint32_t *a = c->a;
    R86GdipObject *brush = object(c->bridge, a[1], GDIP_BRUSH);
    if (!brush) return GDIP_INVALID_PARAMETER;
    if (api->op == FILL_INT) {
        typedef int (WINAPI *Fill)(void *, void *, int, int, int, int);
        Fill paint = GDIP_PROC(c->bridge, Fill, api->name);
        return paint ? paint(graphics, brush->native, (int)a[2], (int)a[3], (int)a[4], (int)a[5])
                     : GDIP_NOT_IMPLEMENTED;
    }
    typedef int (WINAPI *Fill)(void *, void *, float, float, float, float);
    Fill paint = GDIP_PROC(c->bridge, Fill, api->name);
    return paint ? paint(graphics, brush->native, r86_gdiplus_real(a[2]), r86_gdiplus_real(a[3]),
                         r86_gdiplus_real(a[4]), r86_gdiplus_real(a[5]))
                 : GDIP_NOT_IMPLEMENTED;
}

static int configure(R86GdipCall *c, const DrawingApi *api, void *o)
{
    const uint32_t *a = c->a;
    if (api->op == CLIP) {
        typedef int (WINAPI *Clip)(void *, int, int, int, int, int);
        Clip clip = GDIP_PROC(c->bridge, Clip, api->name);
        return clip ? clip(o, (int)a[1], (int)a[2], (int)a[3], (int)a[4], (int)a[5]) : GDIP_NOT_IMPLEMENTED;
    }
    if (api->op == TRANSLATE) {
        typedef int (WINAPI *Translate)(void *, float, float, int);
        Translate translate = GDIP_PROC(c->bridge, Translate, api->name);
        return translate ? translate(o, r86_gdiplus_real(a[1]), r86_gdiplus_real(a[2]), (int)a[3])
                         : GDIP_NOT_IMPLEMENTED;
    }
    if (api->op == RESET) {
        typedef int (WINAPI *Reset)(void *);
        Reset reset = GDIP_PROC(c->bridge, Reset, api->name);
        return reset ? reset(o) : GDIP_NOT_IMPLEMENTED;
    }
    if (api->op == CLEAR || api->op == BRUSH_COLOR) {
        typedef int (WINAPI *SetColor)(void *, UINT32);
        SetColor set_color = GDIP_PROC(c->bridge, SetColor, api->name);
        return set_color ? set_color(o, a[1]) : GDIP_NOT_IMPLEMENTED;
    }
    typedef int (WINAPI *Set)(void *, int);
    Set set = GDIP_PROC(c->bridge, Set, api->name);
    return set ? set(o, (int)a[1]) : GDIP_NOT_IMPLEMENTED;
}

static int draw(R86GdipCall *c, const DrawingApi *api)
{
    if (api->op <= BRUSH_NEW) return create_object(c, api);
    if (api->op == GDIP_DELETE) return r86_gdiplus_return(c, r86_gdiplus_delete(c, api->kind));
    R86GdipObject *o = object(c->bridge, c->a[0], api->kind);
    if (!o) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    if (api->op == PIXEL || api->op == GDIP_SIZE) return query(c, api, o->native);
    if (api->op == FILL_REAL || api->op == FILL_INT) return r86_gdiplus_return(c, fill(c, api, o->native));
    return r86_gdiplus_return(c, configure(c, api, o->native));
}

int r86_gdiplus_drawing(R86GdipCall *c, const char *name, uint32_t va, uint32_t *argc)
{
    for (unsigned i = 0; i < sizeof drawing / sizeof drawing[0]; ++i) {
        const DrawingApi *api = &drawing[i];
        if (strcmp(api->name, name)) continue;
        if (r86_gdiplus_args(c, va, argc, api->words) < 0) return -1;
        if (!c->bridge->sessions) return r86_gdiplus_return(c, GDIP_NOT_INITIALIZED);
        return draw(c, api);
    }
    return 0;
}
#else
void r86_gdiplus_dispose_objects(R86GdiPlus *b) { (void)b; }
int r86_gdiplus_drawing(R86GdipCall *c, const char *name, uint32_t va, uint32_t *argc)
{
    (void)c; (void)name; (void)va; (void)argc;
    return 0;
}
#endif
