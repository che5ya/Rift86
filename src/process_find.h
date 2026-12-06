#ifndef RIFT86_PROCESS_FIND_H
#define RIFT86_PROCESS_FIND_H

#include "platform_bridge.h"

typedef struct R86FindSearch R86FindSearch;
typedef struct {
    R86PlatformBridge *platform;
    R86FindSearch *searches;
    uint32_t serial;
} R86FindBridge;

int r86_find_supported(const char *name);
int r86_find_dispatch(R86FindBridge *bridge, const char *name, uint32_t args_va,
                      uint32_t *argc, uint32_t *value);
void r86_find_close(R86FindBridge *bridge);
#endif
