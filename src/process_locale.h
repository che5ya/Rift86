#ifndef RIFT86_PROCESS_LOCALE_H
#define RIFT86_PROCESS_LOCALE_H

#include "platform_bridge.h"

int r86_locale_supported(const R86ProcessImport *symbol);
int r86_locale_dispatch(R86PlatformBridge *bridge, const R86ProcessImport *symbol,
                        uint32_t args_va, uint32_t *argc, uint32_t *value);
#endif
