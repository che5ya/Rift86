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
/* Checked operations on the same owned strings used by Automation variants.
 * A NULL BSTR has zero length and can be duplicated or released. */
int r86_bstr_length(R86BstrBridge *bridge, uint32_t address, uint32_t *units);
int r86_bstr_release(R86BstrBridge *bridge, uint32_t address);
int r86_bstr_clone(R86BstrBridge *bridge, uint32_t address, uint32_t *copy);
int r86_sys_string_len(R86BstrBridge *bridge, uint32_t args_va,
                       uint32_t *argc, uint32_t *value);
int r86_sys_free_string(R86BstrBridge *bridge, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);
int r86_sys_alloc_string(R86BstrBridge *bridge, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);
int r86_sys_alloc_string_len(R86BstrBridge *bridge, uint32_t args_va,
                             uint32_t *argc, uint32_t *value);

#endif
