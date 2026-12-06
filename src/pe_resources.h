#ifndef RIFT86_PE_RESOURCES_H
#define RIFT86_PE_RESOURCES_H

#include "pe32.h"

typedef struct {
    uint32_t entry_rva, data_rva, size;
} R86PeResource;

/* Find a numeric type and name at this module's resource root, then select
 * the neutral language, the supplied language, its neutral sublanguage,
 * English or the first ID.
 * Returns zero on success, otherwise a Win32 resource lookup error. */
uint32_t r86_pe_resource(const R86PeImage *image, uint16_t type, uint16_t name,
                         uint16_t language, R86PeResource *out);

/* Locate a counted UTF-16 string, in code units, without interpreting its text. */
int r86_pe_resource_string(const R86PeImage *image, const R86PeResource *block,
                           unsigned index, uint32_t *text_rva, uint32_t *units);

#endif
