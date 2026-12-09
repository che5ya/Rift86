/* Path, marker iterator and pen operations for the GDI+ flat interface. */
#include "gdiplus_internal.h"

#ifdef _WIN32
#include "pe_bytes.h"

typedef enum {
    CREATE_PATH, CREATE_POINTS, CLONE_PATH, CREATE_ITER, COLOR_PEN, BRUSH_PEN,
    DESTROY_OBJECT, PATH_DATA, POINT_COUNT, SIMPLE, ARC, INT_RECT, REAL_LINE,
    ITER_NEXT, VISIBLE, FILL_PATH, DRAW_PATH, COLOR, PEN_WIDTH
} PathOp;
typedef struct { const char *name; PathOp op; GdipKind kind; unsigned words; } PathApi;

static const PathApi paths[] = {
    {"GdipCreatePath", CREATE_PATH, GDIP_PATH, 2},
    {"GdipCreatePath2", CREATE_POINTS, GDIP_PATH, 5},
    {"GdipClonePath", CLONE_PATH, GDIP_PATH, 2},
    {"GdipCreatePathIter", CREATE_ITER, GDIP_PATH_ITER, 2},
    {"GdipCreatePen1", COLOR_PEN, GDIP_PEN, 4},
    {"GdipCreatePen2", BRUSH_PEN, GDIP_PEN, 4},
    {"GdipDeletePath", DESTROY_OBJECT, GDIP_PATH, 1},
    {"GdipDeletePathIter", DESTROY_OBJECT, GDIP_PATH_ITER, 1},
    {"GdipDeletePen", DESTROY_OBJECT, GDIP_PEN, 1},
    {"GdipGetPathData", PATH_DATA, GDIP_PATH, 2},
    {"GdipGetPointCount", POINT_COUNT, GDIP_PATH, 2},
    {"GdipClosePathFigure", SIMPLE, GDIP_PATH, 1},
    {"GdipStartPathFigure", SIMPLE, GDIP_PATH, 1},
    {"GdipSetPathMarker", SIMPLE, GDIP_PATH, 1},
    {"GdipPathIterRewind", SIMPLE, GDIP_PATH_ITER, 1},
    {"GdipAddPathArcI", ARC, GDIP_PATH, 7},
    {"GdipAddPathEllipseI", INT_RECT, GDIP_PATH, 5},
    {"GdipAddPathRectangleI", INT_RECT, GDIP_PATH, 5},
    {"GdipAddPathLineI", INT_RECT, GDIP_PATH, 5},
    {"GdipAddPathLine", REAL_LINE, GDIP_PATH, 5},
    {"GdipPathIterNextMarkerPath", ITER_NEXT, GDIP_PATH_ITER, 3},
    {"GdipIsVisiblePathPointI", VISIBLE, GDIP_PATH, 5},
    {"GdipFillPath", FILL_PATH, GDIP_GRAPHICS, 3},
    {"GdipDrawPath", DRAW_PATH, GDIP_GRAPHICS, 3},
    {"GdipSetPenColor", COLOR, GDIP_PEN, 2},
    {"GdipSetPenWidth", PEN_WIDTH, GDIP_PEN, 2},
};

static int create_pen(R86GdipCall *c, const PathApi *api, void **out)
{
    const uint32_t *a = c->a;
    float width = r86_gdiplus_real(a[1]);
    if (api->op == COLOR_PEN) {
        typedef int (WINAPI *Create)(uint32_t, float, int, void **);
        Create create = GDIP_PROC(c->bridge, Create, api->name);
        return create ? create(a[0], width, (int)a[2], out) : GDIP_NOT_IMPLEMENTED;
    }
    typedef int (WINAPI *Create)(void *, float, int, void **);
    void *brush = r86_gdiplus_native(c->bridge, a[0], GDIP_BRUSH);
    if (!brush) return GDIP_INVALID_PARAMETER;
    Create create = GDIP_PROC(c->bridge, Create, api->name);
    return create ? create(brush, width, (int)a[2], out) : GDIP_NOT_IMPLEMENTED;
}

static int create_native(R86GdipCall *c, const PathApi *api, void **out)
{
    if (api->op == CREATE_POINTS) return r86_gdiplus_create_path_data(c, out);
    if (api->op == COLOR_PEN || api->op == BRUSH_PEN) return create_pen(c, api, out);
    if (api->op == CREATE_PATH) {
        typedef int (WINAPI *Create)(int, void **);
        Create create = GDIP_PROC(c->bridge, Create, api->name);
        return create ? create((int)c->a[0], out) : GDIP_NOT_IMPLEMENTED;
    }
    uint32_t id = c->a[api->op == CREATE_ITER ? 1 : 0];
    void *path = r86_gdiplus_native(c->bridge, id, GDIP_PATH);
    if (api->op == CREATE_ITER) {
        if (id && !path) return GDIP_INVALID_PARAMETER;
        typedef int (WINAPI *Create)(void **, void *);
        Create create = GDIP_PROC(c->bridge, Create, api->name);
        return create ? create(out, path) : GDIP_NOT_IMPLEMENTED;
    }
    if (!path) return GDIP_INVALID_PARAMETER;
    typedef int (WINAPI *Create)(void *, void **);
    Create create = GDIP_PROC(c->bridge, Create, api->name);
    return create ? create(path, out) : GDIP_NOT_IMPLEMENTED;
}

static int create_object(R86GdipCall *c, const PathApi *api)
{
    uint32_t va = c->a[api->op == CREATE_ITER ? 0 : api->words - 1];
    if (!va) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    uint8_t *out = r86_process_span(c->bridge->platform->process, va, 4, 1);
    if (!out) return r86_gdiplus_fault(c, va);
    void *native = NULL;
    int status = create_native(c, api, &native);
    if (status < 0) return -1;
    if (status != GDIP_OK) return r86_gdiplus_return(c, status);
    return r86_gdiplus_publish(c, api->kind, native, out);
}

static int edit_path(R86GdipCall *c, const PathApi *api, void *o)
{
    const uint32_t *a = c->a;
    if (api->op == SIMPLE) {
        typedef int (WINAPI *Edit)(void *);
        Edit edit = GDIP_PROC(c->bridge, Edit, api->name);
        return edit ? edit(o) : GDIP_NOT_IMPLEMENTED;
    }
    if (api->op == ARC) {
        typedef int (WINAPI *Edit)(void *, int, int, int, int, float, float);
        Edit edit = GDIP_PROC(c->bridge, Edit, api->name);
        return edit ? edit(o, (int)a[1], (int)a[2], (int)a[3], (int)a[4],
                           r86_gdiplus_real(a[5]), r86_gdiplus_real(a[6])) : GDIP_NOT_IMPLEMENTED;
    }
    if (api->op == REAL_LINE) {
        typedef int (WINAPI *Edit)(void *, float, float, float, float);
        Edit edit = GDIP_PROC(c->bridge, Edit, api->name);
        return edit ? edit(o, r86_gdiplus_real(a[1]), r86_gdiplus_real(a[2]),
                           r86_gdiplus_real(a[3]), r86_gdiplus_real(a[4])) : GDIP_NOT_IMPLEMENTED;
    }
    typedef int (WINAPI *Edit)(void *, int, int, int, int);
    Edit edit = GDIP_PROC(c->bridge, Edit, api->name);
    return edit ? edit(o, (int)a[1], (int)a[2], (int)a[3], (int)a[4]) : GDIP_NOT_IMPLEMENTED;
}

static int query(R86GdipCall *c, const PathApi *api, void *o)
{
    uint32_t va = c->a[api->op == VISIBLE ? 4 : 1];
    if (!va) return GDIP_INVALID_PARAMETER;
    uint8_t *out = r86_process_span(c->bridge->platform->process, va, 4, 1);
    if (!out) return r86_gdiplus_fault(c, va);
    int value = 0, status;
    if (api->op == ITER_NEXT) {
        typedef int (WINAPI *Query)(void *, int *, void *);
        void *path = r86_gdiplus_native(c->bridge, c->a[2], GDIP_PATH);
        if (c->a[2] && !path) return GDIP_INVALID_PARAMETER;
        Query get = GDIP_PROC(c->bridge, Query, api->name);
        status = get ? get(o, &value, path) : GDIP_NOT_IMPLEMENTED;
    } else if (api->op == VISIBLE) {
        typedef int (WINAPI *Query)(void *, int, int, void *, BOOL *);
        void *graphics = r86_gdiplus_native(c->bridge, c->a[3], GDIP_GRAPHICS);
        if (c->a[3] && !graphics) return GDIP_INVALID_PARAMETER;
        Query get = GDIP_PROC(c->bridge, Query, api->name);
        status = get ? get(o, (int)c->a[1], (int)c->a[2], graphics, &value) : GDIP_NOT_IMPLEMENTED;
    } else {
        typedef int (WINAPI *Query)(void *, int *);
        Query get = GDIP_PROC(c->bridge, Query, api->name);
        status = get ? get(o, &value) : GDIP_NOT_IMPLEMENTED;
    }
    if (status == GDIP_OK) r86_put_u32(out, (uint32_t)value);
    return status;
}

static int paint(R86GdipCall *c, const PathApi *api, void *o)
{
    if (api->op == COLOR) {
        typedef int (WINAPI *Set)(void *, uint32_t);
        Set set = GDIP_PROC(c->bridge, Set, api->name);
        return set ? set(o, c->a[1]) : GDIP_NOT_IMPLEMENTED;
    }
    if (api->op == PEN_WIDTH) {
        typedef int (WINAPI *Set)(void *, float);
        Set set = GDIP_PROC(c->bridge, Set, api->name);
        return set ? set(o, r86_gdiplus_real(c->a[1])) : GDIP_NOT_IMPLEMENTED;
    }
    typedef int (WINAPI *Draw)(void *, void *, void *);
    void *tool = r86_gdiplus_native(c->bridge, c->a[1], api->op == FILL_PATH ? GDIP_BRUSH : GDIP_PEN);
    void *path = r86_gdiplus_native(c->bridge, c->a[2], GDIP_PATH);
    if (!path || !tool) return GDIP_INVALID_PARAMETER;
    Draw draw = GDIP_PROC(c->bridge, Draw, api->name);
    return draw ? draw(o, tool, path) : GDIP_NOT_IMPLEMENTED;
}

static int apply(R86GdipCall *c, const PathApi *api)
{
    if (api->op <= BRUSH_PEN) return create_object(c, api);
    if (api->op == DESTROY_OBJECT) return r86_gdiplus_return(c, r86_gdiplus_delete(c, api->kind));
    void *native = r86_gdiplus_native(c->bridge, c->a[0], api->kind);
    if (!native) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    int status;
    switch (api->op) {
    case PATH_DATA: status = r86_gdiplus_read_path_data(c, native); break;
    case POINT_COUNT:
    case ITER_NEXT:
    case VISIBLE: status = query(c, api, native); break;
    case FILL_PATH:
    case DRAW_PATH:
    case COLOR:
    case PEN_WIDTH: status = paint(c, api, native); break;
    default: status = edit_path(c, api, native); break;
    }
    return status < 0 ? -1 : r86_gdiplus_return(c, status);
}

int r86_gdiplus_paths(R86GdipCall *c, const char *name, uint32_t va, uint32_t *argc)
{
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i) {
        const PathApi *api = &paths[i];
        if (strcmp(api->name, name)) continue;
        if (r86_gdiplus_args(c, va, argc, api->words) < 0) return -1;
        if (!c->bridge->sessions) return r86_gdiplus_return(c, GDIP_NOT_INITIALIZED);
        return apply(c, api);
    }
    return 0;
}
#endif
