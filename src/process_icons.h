#ifndef RIFT86_PROCESS_ICONS_H
#define RIFT86_PROCESS_ICONS_H

#include "platform_bridge.h"

typedef struct R86IconResource R86IconResource;
typedef struct {
    R86PlatformBridge *platform;
    R86IconResource *resources;
    uint32_t current, borrowed_serial;
    uintptr_t initial_cursor, last_cursor;
    int cursor_changed;
} R86IconBridge;

int r86_icons_supported(const char *name);
int r86_icons_dispatch(R86IconBridge *bridge, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value);
/* A null guest handle is valid. No guest value is used as a native handle. */
int r86_icons_host(const R86IconBridge *bridge, uint32_t id, int is_cursor, uintptr_t *native);
/* Translate a native cursor without taking ownership of it. */
int r86_icons_borrow_cursor(R86IconBridge *bridge, uintptr_t native, uint32_t *id);
/* Call after windows and classes have released their native handles. */
void r86_icons_close(R86IconBridge *bridge);
#endif
