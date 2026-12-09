#ifndef RIFT86_GDIPLUS_INTERNAL_H
#define RIFT86_GDIPLUS_INTERNAL_H

#include "process_gdiplus.h"
#include <stdbool.h>

enum {
    GDIP_OK, GDIP_GENERIC_ERROR, GDIP_INVALID_PARAMETER, GDIP_OUT_OF_MEMORY, GDIP_OBJECT_BUSY,
    GDIP_NOT_IMPLEMENTED = 6, GDIP_WIN32_ERROR = 7, GDIP_WRONG_STATE = 8,
    GDIP_VERSION_UNSUPPORTED = 17, GDIP_NOT_INITIALIZED = 18
};

typedef struct {
    R86GdiPlus *bridge;
    uint32_t a[10];
    uint32_t *value;
} R86GdipCall;

int r86_gdiplus_args(R86GdipCall *call, uint32_t args_va, uint32_t *argc, unsigned count);
uint32_t r86_gdiplus_new_id(R86GdiPlus *bridge);
int r86_gdiplus_drawing(R86GdipCall *call, const char *name, uint32_t args_va, uint32_t *argc);
void r86_gdiplus_dispose_objects(R86GdiPlus *bridge);

static inline int r86_gdiplus_return(R86GdipCall *call, uint32_t status)
{
    *call->value = status;
    return 1;
}

static inline int r86_gdiplus_fault(R86GdipCall *call, uint32_t va)
{
    *call->value = va;
    return -1;
}

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string.h>

#define GDIP_PROC(bridge, type, name) \
    ((type)(uintptr_t)GetProcAddress((HMODULE)(bridge)->module, (name)))

typedef enum {
    GDIP_BITMAP, GDIP_GRAPHICS, GDIP_BRUSH, GDIP_PATH, GDIP_PATH_ITER, GDIP_PEN
} GdipKind;

void *r86_gdiplus_native(R86GdiPlus *bridge, uint32_t id, GdipKind kind);
int r86_gdiplus_publish(R86GdipCall *call, GdipKind kind, void *native, uint8_t *out);
int r86_gdiplus_delete(R86GdipCall *call, GdipKind kind);
int r86_gdiplus_paths(R86GdipCall *call, const char *name, uint32_t va, uint32_t *argc);
int r86_gdiplus_create_path_data(R86GdipCall *call, void **native);
int r86_gdiplus_read_path_data(R86GdipCall *call, void *native);

static inline float r86_gdiplus_real(uint32_t bits)
{
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}
#endif
#endif
