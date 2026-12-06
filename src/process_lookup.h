#ifndef RIFT86_PROCESS_LOOKUP_H
#define RIFT86_PROCESS_LOOKUP_H

#include "platform_bridge.h"

int r86_lookup_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);

typedef struct {
    R86PlatformBridge *bridge;
    uint32_t a[8];
    uint32_t *value;
} R86LookupCall;
int r86_codepage_convert(R86LookupCall *call, int to_wide);
uint32_t r86_codepage_ansi(void);
uint32_t r86_codepage_oem(void);

#endif
