#ifndef RIFT86_PE_IMPORTS_H
#define RIFT86_PE_IMPORTS_H

#include "pe32.h"

typedef struct {
    uint32_t rva, size;
} R86PeRange;

typedef struct {
    R86PeRange descriptors, iat, resources, config, tls;
} R86PeDirectories;

/* A bounded view of original initialized section bytes, before IAT writes.
 * Section bounds and non-overlap were verified by the image mapper. */
typedef struct {
    R86PeRange range;
    const uint8_t *original;
    uint32_t virtual_size;
    int executable;
    int writable;
} R86PeRegion;

R86PeStatus r86_pe_bind_imports(const R86PeDirectories *dirs, const R86PeRegion *regions,
                                unsigned count, R86PeImage *image, R86PeImportError *error);

#endif
