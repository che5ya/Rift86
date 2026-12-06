#ifndef RIFT86_VARIANT_BRIDGE_H
#define RIFT86_VARIANT_BRIDGE_H

#include "bstr_bridge.h"

typedef struct {
    const R86PeImage *image;
    R86BstrBridge *bstr;
    const char *unsupported_api;
    const char *unsupported_operand; /* Source or destination of a rejected operation. */
    uint16_t unsupported_type;
} R86VariantBridge;

int r86_variant_clear(R86VariantBridge *bridge, uint32_t args_va,
                      uint32_t *argc, uint32_t *value);
int r86_variant_copy(R86VariantBridge *bridge, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);

#endif
