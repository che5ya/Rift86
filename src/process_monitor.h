#ifndef RIFT86_PROCESS_MONITOR_H
#define RIFT86_PROCESS_MONITOR_H

#include "platform_bridge.h"

typedef struct R86Monitor R86Monitor;
typedef struct {
    R86PlatformBridge *platform;
    R86Monitor *monitors;
    uint32_t cursor_x, cursor_y;
    int guest_cursor_set;
} R86MonitorBridge;

int r86_monitor_supported(const char *name);
int r86_monitor_dispatch(R86MonitorBridge *bridge, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);
void r86_monitor_close(R86MonitorBridge *bridge);

#endif
