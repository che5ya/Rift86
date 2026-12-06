#ifndef RIFT86_BSTR_BRIDGE_H
#define RIFT86_BSTR_BRIDGE_H

#include "pe32.h"

typedef struct {
    const R86PeImage *image;
    uint32_t used; /* Bytes consumed in the guest arena after the PE image. */
} R86BstrBridge;

int r86_sys_alloc_string(R86BstrBridge *bridge, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);
int r86_sys_alloc_string_len(R86BstrBridge *bridge, uint32_t args_va,
                             uint32_t *argc, uint32_t *value);

#endif
