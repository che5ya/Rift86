/* Translate the pointer fields of PE32 GDI+ path data before calling Windows. */
#include "gdiplus_internal.h"

#ifdef _WIN32
#include "pe_bytes.h"
#include <stdlib.h>

typedef struct { float x, y; } PathPoint;
typedef struct { int count; PathPoint *points; uint8_t *types; } NativePathData;

static bool fits_points(int count)
{
    return count >= 0 && (size_t)count <= SIZE_MAX / (sizeof(PathPoint) + 1);
}

static PathPoint *allocate_points(int count)
{
    return malloc(count ? (size_t)count * (sizeof(PathPoint) + 1) : sizeof(PathPoint));
}

int r86_gdiplus_create_path_data(R86GdipCall *c, void **native)
{
    typedef int (WINAPI *Create)(const PathPoint *, const uint8_t *, int, int, void **);
    int count = (int)c->a[2];
    if (!c->a[0] || !c->a[1] || !fits_points(count) || !count) return GDIP_INVALID_PARAMETER;
    size_t point_bytes = (size_t)count * sizeof(PathPoint);
    R86Process *p = c->bridge->platform->process;
    const uint8_t *points = r86_process_span(p, c->a[0], point_bytes, 0);
    const uint8_t *types = r86_process_span(p, c->a[1], (size_t)count, 0);
    if (!points || !types) return r86_gdiplus_fault(c, !points ? c->a[0] : c->a[1]);
    PathPoint *copy = allocate_points(count);
    if (!copy) return GDIP_OUT_OF_MEMORY;
    uint8_t *copy_types = (uint8_t *)(copy + count);
    memcpy(copy, points, point_bytes);
    memcpy(copy_types, types, (size_t)count);
    Create create = GDIP_PROC(c->bridge, Create, "GdipCreatePath2");
    int status = create ? create(copy, copy_types, count, (int)c->a[3], native) : GDIP_NOT_IMPLEMENTED;
    free(copy);
    return status;
}

static int copy_path_data(R86GdipCall *c, void *path, uint8_t *guest, int count)
{
    typedef int (WINAPI *Get)(void *, NativePathData *);
    R86Process *p = c->bridge->platform->process;
    uint32_t points_va = pe_u32(guest + 4), types_va = pe_u32(guest + 8);
    if (count && (!points_va || !types_va)) return GDIP_INVALID_PARAMETER;
    size_t point_bytes = (size_t)count * sizeof(PathPoint);
    uint8_t *points = count ? r86_process_span(p, points_va, point_bytes, 1) : NULL;
    uint8_t *types = count ? r86_process_span(p, types_va, (size_t)count, 1) : NULL;
    if (count && (!points || !types)) return r86_gdiplus_fault(c, !points ? points_va : types_va);
    PathPoint *copy = allocate_points(count);
    if (!copy) return GDIP_OUT_OF_MEMORY;
    NativePathData data = {count, copy, (uint8_t *)(copy + count)};
    Get get = GDIP_PROC(c->bridge, Get, "GdipGetPathData");
    int status = get ? get(path, &data) : GDIP_NOT_IMPLEMENTED;
    if (status == GDIP_OK && data.count >= 0 && data.count <= count) {
        if (data.count) {
            memcpy(points, copy, (size_t)data.count * sizeof *copy);
            memcpy(types, (uint8_t *)(copy + count), (size_t)data.count);
        }
        r86_put_u32(guest, (uint32_t)data.count);
    } else if (status == GDIP_OK) status = GDIP_GENERIC_ERROR;
    free(copy);
    return status;
}

int r86_gdiplus_read_path_data(R86GdipCall *c, void *path)
{
    typedef int (WINAPI *Count)(void *, int *);
    if (!c->a[1]) return GDIP_INVALID_PARAMETER;
    uint8_t *guest = r86_process_span(c->bridge->platform->process, c->a[1], 12, 1);
    if (!guest) return r86_gdiplus_fault(c, c->a[1]);
    int count = 0;
    Count get_count = GDIP_PROC(c->bridge, Count, "GdipGetPointCount");
    int status = get_count ? get_count(path, &count) : GDIP_NOT_IMPLEMENTED;
    if (status != GDIP_OK) return status;
    if (!fits_points(count) || count > (int)pe_u32(guest)) return GDIP_INVALID_PARAMETER;
    return copy_path_data(c, path, guest, count);
}
#endif
