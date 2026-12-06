#ifndef RIFT86_PROCESS_GUI_H
#define RIFT86_PROCESS_GUI_H

#include "platform_bridge.h"

typedef struct R86WindowMessage R86WindowMessage;
typedef struct {
    R86PlatformBridge *platform;
    unsigned ole_depth;
    uint32_t control_groups;
    R86WindowMessage *messages; /* Headless host's registered-message namespace. */
} R86GuiBridge;

int r86_gui_supported(const R86ProcessImport *symbol);
int r86_gui_dispatch(R86GuiBridge *bridge, const R86ProcessImport *symbol, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);
/* Balance any outstanding native OleInitialize calls on this same thread. */
void r86_gui_close(R86GuiBridge *bridge);
#endif
