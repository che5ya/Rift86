#ifndef RIFT86_PROCESS_STARTUP_H
#define RIFT86_PROCESS_STARTUP_H

#include "platform_bridge.h"

int r86_startup_supported(const char *name);
int r86_startup_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);
#endif
