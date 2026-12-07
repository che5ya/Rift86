#ifndef RIFT86_IMPORT_CATALOG_H
#define RIFT86_IMPORT_CATALOG_H

#include <stdint.h>

#define R86_PROCESS_IMPORT_BASE UINT32_C(0xfff00000)
enum { R86_PROCESS_IMPORT_SLOTS = 4096, R86_FIXED_IMPORT_SLOTS = 14 };
typedef struct {
    uint8_t bits[(R86_PROCESS_IMPORT_SLOTS + R86_FIXED_IMPORT_SLOTS + 7) / 8];
} R86ImportTargets;
void r86_import_target_add(R86ImportTargets *set, uint32_t target);
int r86_import_target_has(const R86ImportTargets *set, uint32_t target);
enum { R86_CRT_STATIC_BYTES = 32768, R86_CRT_ADJUST_FDIV = 0, R86_CRT_IOB = 32,
       R86_CRT_ACMDLN = 144, R86_CRT_NULLSTR = 148, R86_CRT_NPOS = 152 };

typedef struct {
    const char *dll, *name;
} R86ProcessImport;

/* Entries identify IAT targets. Dispatch decides whether a called API is supported. */
uint32_t r86_process_import(const char *dll, const char *name, uint32_t crt_base);
const R86ProcessImport *r86_process_symbol(uint32_t target);
int r86_same_dll(const char *name, const char *canonical);

#endif
