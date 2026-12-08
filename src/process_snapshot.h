#ifndef RIFT86_PROCESS_SNAPSHOT_H
#define RIFT86_PROCESS_SNAPSHOT_H
#include "platform_bridge.h"

typedef struct {
    uint32_t id;
    int consumed;
} R86ModuleSnapshot;

typedef struct {
    R86PlatformBridge *platform;
    uint32_t serial;
    R86ModuleSnapshot slots[16];
} R86SnapshotBridge;

int r86_snapshot_supported(const char *name);
int r86_snapshot_dispatch(R86SnapshotBridge *bridge, const char *name, uint32_t args_va,
                           uint32_t *argc, uint32_t *value);
#endif
