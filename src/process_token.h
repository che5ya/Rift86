#ifndef RIFT86_PROCESS_TOKEN_H
#define RIFT86_PROCESS_TOKEN_H

#include "platform_bridge.h"

typedef struct R86TokenHandle R86TokenHandle;
typedef struct {
    R86PlatformBridge *platform;
    R86TokenHandle *handles;
    uint32_t serial;
} R86TokenBridge;

int r86_token_supported(const char *name);
/* Also accepts KERNEL32!CloseHandle, returning zero for other handle families. */
int r86_token_dispatch(R86TokenBridge *bridge, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value);
void r86_token_close(R86TokenBridge *bridge);

#endif
