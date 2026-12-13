#ifndef RIFT86_PE32_H
#define RIFT86_PE32_H

#include "import_catalog.h"

#include <stddef.h>
#include <stdint.h>

typedef enum {
    R86_PE_OK,
    R86_PE_ARGUMENT,
    R86_PE_HEADER,
    R86_PE_TARGET,
    R86_PE_DIRECTORY,
    R86_PE_LAYOUT,
    R86_PE_SECTION,
    R86_PE_OVERLAP,
    R86_PE_ENTRY,
    R86_PE_NO_MEMORY,
    R86_PE_IMPORT,
    R86_PE_UNRESOLVED,
    R86_PE_RESOURCE,
    R86_PE_RELOCATION,
    R86_PE_RELOCATION_TYPE,
    R86_PE_LOAD_CONFIG,
    R86_PE_COOKIE_FAILURE,
    R86_PE_CERTIFICATE,
    R86_PE_DEBUG,
    R86_PE_TLS,
    R86_PE_TLS_PROCESS
} R86PeStatus;

enum { R86_PE_TLS_MAX_CALLBACKS = 128 };
enum { R86_PE_SUBSYSTEM_GUI = 2, R86_PE_SUBSYSTEM_CONSOLE = 3 };
typedef struct {
    uint32_t index_rva, template_rva, template_size, zero_fill, alignment;
    unsigned callback_count;
    uint32_t callbacks[R86_PE_TLS_MAX_CALLBACKS]; /* Validated guest VAs. */
} R86PeTls;

typedef struct {
    uint8_t *bytes;
    size_t size;          /* Image, guest heap and private interpreter stack. */
    uint32_t image_size;
    uint32_t resource_rva, resource_size; /* Validated file-backed PE resource tree. */
    uint32_t heap_size;   /* Bytes starting at image_size; stack follows. */
    uint32_t process_rva, process_size; /* Optional process memory between BSTRs and stack. */
    unsigned import_count;
    uint32_t base;        /* Preferred guest image base. */
    uint32_t entry;       /* Absolute guest entry address. */
    uint16_t subsystem;   /* Validated Windows GUI or console subsystem. */
    uint32_t code_rva;    /* Executable section containing entry. */
    uint32_t code_size;   /* Initialized bytes, excluding file padding. */
    R86PeTls tls;
    uint32_t cfg_slot; /* Guest VA of the active x86 CFG check pointer. */
    R86ImportTargets cfg_imports;
} R86PeImage;

typedef struct {
    char dll[256];
    char symbol[256];
    uint32_t directory_index; /* For R86_PE_DIRECTORY, including index zero. */
} R86PeImportError;

/* Supply an unused output struct. Success transfers ownership of bytes to
 * the caller (free); failure leaves *out zeroed. No host code is executed. */
R86PeStatus r86_pe_load(const uint8_t *file, size_t length, R86PeImage *out);
/* When supplied, error identifies the DLL and symbol for R86_PE_UNRESOLVED,
 * or the optional-header data directory index for R86_PE_DIRECTORY. */
R86PeStatus r86_pe_load_ex(const uint8_t *file, size_t length, R86PeImage *out,
                           R86PeImportError *error);
R86PeStatus r86_pe_load_process(const uint8_t *file, size_t length, R86PeImage *out,
                                R86PeImportError *error);
const char *r86_pe_message(R86PeStatus status);

#endif
