#ifndef RIFT86_PE_RELOC_H
#define RIFT86_PE_RELOC_H

#include "pe_imports.h"

/* bytes covers the complete initialized relocation directory. ranges lists
 * disjoint, nonempty virtual ranges for the headers and mapped sections.
 * The validator sorts and coalesces this scratch list but never writes to the image. */
R86PeStatus r86_pe_check_relocations(const uint8_t *bytes, size_t size, uint32_t image_size,
                                     R86PeRange *ranges, size_t count);

#endif
