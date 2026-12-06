#ifndef RIFT86_WINDOW_GDI_H
#define RIFT86_WINDOW_GDI_H
#include "window_bridge.h"

typedef struct R86GdiObject R86GdiObject;
typedef struct {
    R86WindowBridge *window;
    R86GdiObject *objects;
    uint32_t next_id;
} R86GdiBridge;

int r86_gdi_dispatch(R86GdiBridge *gdi, const R86ProcessImport *symbol, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);
void r86_gdi_close(R86GdiBridge *gdi);
#endif
