#ifndef RIFT86_PROCESS_GDIPLUS_H
#define RIFT86_PROCESS_GDIPLUS_H

#include "platform_bridge.h"
#include "window_gdi.h"

#define R86_GDIPLUS_HOOK "@NotificationHook"
#define R86_GDIPLUS_UNHOOK "@NotificationUnhook"

typedef struct R86GdipSession R86GdipSession;
typedef struct R86GdipObject R86GdipObject;
typedef struct {
    R86PlatformBridge *platform;
    R86GdiBridge *gdi;
    R86GdipSession *sessions;
    R86GdipObject *objects;
    uintptr_t module;
    uint32_t next_id, initial_thread;
} R86GdiPlus;

int r86_gdiplus_dispatch(R86GdiPlus *bridge, const R86ProcessImport *symbol, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);
void r86_gdiplus_close(R86GdiPlus *bridge);
#endif
