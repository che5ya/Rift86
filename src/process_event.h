#ifndef RIFT86_PROCESS_EVENT_H
#define RIFT86_PROCESS_EVENT_H

#include "event_host.h"
#include "platform_bridge.h"

typedef struct R86EventHandle R86EventHandle;
typedef struct {
    R86PlatformBridge *platform;
    struct R86ThreadBridge *threads;
    R86EventHost host;
    R86EventHandle *handles;
    uint32_t serial;
} R86EventBridge;

bool r86_event_supported(const char *name);
/* CloseHandle falls through for other guest handle families. */
int r86_event_dispatch(R86EventBridge *bridge, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value);
void r86_event_close(R86EventBridge *bridge);

#endif
