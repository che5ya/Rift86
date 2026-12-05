#ifndef RIFT86_INTERNAL_H
#define RIFT86_INTERNAL_H

#include "rift86.h"

/* Internal entry for section-bound adapters. memory.code_size is the
 * exclusive end RVA of the fetch window and code_rva is its first byte.
 */
#if defined(__GNUC__) && !defined(_WIN32)
__attribute__((visibility("hidden")))
#endif
R86Result r86_call_mapped_from(R86Cpu *cpu, R86Memory memory, const R86Call *call,
                               uint32_t code_rva);

#endif
