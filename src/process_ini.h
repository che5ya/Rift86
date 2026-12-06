#ifndef RIFT86_PROCESS_INI_H
#define RIFT86_PROCESS_INI_H
#include "platform_bridge.h"

int r86_ini_supported(const char *name);
int r86_ini_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);
#endif
