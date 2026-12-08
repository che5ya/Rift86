#ifndef RIFT86_PROCESS_REGISTRY_H
#define RIFT86_PROCESS_REGISTRY_H
#include "platform_bridge.h"

typedef struct R86RegistryHandle R86RegistryHandle;
typedef struct {
    R86PlatformBridge *platform;
    R86RegistryHandle *handles;
    uint32_t serial;
} R86Registry;

int r86_registry_supported(const char *name);
int r86_registry_dispatch(R86Registry *registry, const char *name, uint32_t args_va,
                           uint32_t *argc, uint32_t *value);
void r86_registry_close(R86Registry *registry);
#endif
