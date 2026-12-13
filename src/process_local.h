#ifndef RIFT86_PROCESS_LOCAL_H
#define RIFT86_PROCESS_LOCAL_H

#include "platform_bridge.h"

typedef struct R86LocalBlock R86LocalBlock;
typedef struct {
    R86PlatformBridge *platform;
    R86LocalBlock *blocks;
} R86LocalBridge;

uint32_t r86_local_alloc_fixed(R86LocalBridge *bridge, uint32_t bytes);
uint8_t *r86_local_clipboard_span(R86LocalBridge *bridge, uint32_t handle, uint32_t *bytes);
uint32_t r86_local_clipboard_copy(R86LocalBridge *bridge, const void *data, uint32_t bytes);
void r86_local_clipboard_adopt(R86LocalBridge *bridge, uint32_t handle);
void r86_local_clipboard_release(R86LocalBridge *bridge, uint32_t handle);
int r86_local_supported(const char *name);
int r86_local_dispatch(R86LocalBridge *bridge, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value);
void r86_local_close(R86LocalBridge *bridge);
#endif
