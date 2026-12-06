#ifndef RIFT86_BSTR_BRIDGE_H
#define RIFT86_BSTR_BRIDGE_H

#include "pe32.h"

typedef struct R86BstrBlock R86BstrBlock;

typedef struct {
    const R86PeImage *image;
    R86BstrBlock *live;       /* Host records in ascending guest address order. */
    R86BstrBlock *before_gap; /* Skip the fully occupied prefix on allocation. */
} R86BstrBridge;

void r86_bstr_bridge_close(R86BstrBridge *bridge);
int r86_sys_free_string(R86BstrBridge *bridge, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);
int r86_sys_alloc_string(R86BstrBridge *bridge, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);
int r86_sys_alloc_string_len(R86BstrBridge *bridge, uint32_t args_va,
                             uint32_t *argc, uint32_t *value);

#endif
