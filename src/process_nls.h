#ifndef RIFT86_PROCESS_NLS_H
#define RIFT86_PROCESS_NLS_H

#include "platform_bridge.h"

typedef struct {
    R86PlatformBridge *b;
    uint32_t a[6], *value;
} R86LocaleCall;

int r86_nls_type(R86LocaleCall *call);
int r86_nls_map(R86LocaleCall *call);
int r86_nls_compare(R86LocaleCall *call);
#endif
