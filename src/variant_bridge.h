#ifndef RIFT86_VARIANT_BRIDGE_H
#define RIFT86_VARIANT_BRIDGE_H

#include "pe32.h"

typedef struct {
    const R86PeImage *image;
    const char *unsupported_operand; /* Source or destination of a rejected copy. */
    uint16_t unsupported_type;
} R86VariantBridge;

int r86_variant_copy(R86VariantBridge *bridge, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);

#endif
