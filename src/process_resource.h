#ifndef RIFT86_PROCESS_RESOURCE_H
#define RIFT86_PROCESS_RESOURCE_H

#include "platform_bridge.h"

int r86_resource_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                          uint32_t *argc, uint32_t *value);
void r86_resource_close(R86PlatformBridge *bridge);

#endif
