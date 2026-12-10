#ifndef RIFT86_WINDOW_GDI_H
#define RIFT86_WINDOW_GDI_H
#include "window_bridge.h"
#include "process_mapping.h"

typedef struct R86GdiObject R86GdiObject;
typedef struct R86GdiBridge {
    R86WindowBridge *window;
    R86MappingBridge *mapping;
    R86GdiObject *objects;
    uint32_t next_id;
} R86GdiBridge;

int r86_gdi_dispatch(R86GdiBridge *gdi, const R86ProcessImport *symbol, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);
int r86_gdi_image_handle(const R86GdiBridge *gdi, uint32_t id, uintptr_t *native);
int r86_gdi_class_brush(const R86GdiBridge *gdi, uint32_t id, uintptr_t *native);
uint32_t r86_gdi_control_font(R86GdiBridge *gdi, uintptr_t native);
int r86_gdi_font_handle(const R86GdiBridge *gdi, uint32_t id, uintptr_t *native);
void r86_gdi_release_window_dcs(R86GdiBridge *gdi);
void r86_gdi_close(R86GdiBridge *gdi);
#endif
