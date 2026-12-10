#ifndef RIFT86_PROCESS_MAPPING_H
#define RIFT86_PROCESS_MAPPING_H

#include "platform_bridge.h"

typedef struct R86Section R86Section;
typedef struct {
    R86PlatformBridge *platform;
    R86Section *sections;
    struct R86MappingView *views;
    uint32_t serial;
} R86MappingBridge;

int r86_mapping_supported(const char *name);
int r86_mapping_dispatch(R86MappingBridge *bridge, const char *name, uint32_t va,
                         uint32_t *argc, uint32_t *value);
R86Section *r86_mapping_pin(R86MappingBridge *bridge, uint32_t handle, uint32_t offset,
                            uint32_t bytes, uint32_t *address);
void r86_mapping_unpin(R86MappingBridge *bridge, R86Section *section);
void r86_mapping_close(R86MappingBridge *bridge);
#endif
