#ifndef RIFT86_PROCESS_H
#define RIFT86_PROCESS_H

#include "pe32.h"
#include "import_catalog.h"

typedef struct R86Allocation R86Allocation;
typedef struct R86Heap {
    uint32_t handle, limit, used;
    struct R86Heap *next;
} R86Heap;
enum { R86_TLS_SLOTS = 1088 };
enum { R86_DEFAULT_HEAP = 0x72000000, R86_HEAP_ZERO_MEMORY = 8, R86_HEAP_IN_PLACE_ONLY = 16 };
typedef struct {
    const R86PeImage *image;
    uint32_t crt, argc, argv, envp, command_line_w, command_line_a, module_name_w, module_name_a;
    uint32_t exit_code;
    int exited;
    int file_apis_oem; /* Narrow Win32 filename APIs start in ANSI mode. */
    uint32_t unhandled_filter, error_mode;
    int error_mode_initialized;
    uint32_t tls_values[R86_TLS_SLOTS]; /* Win32 dynamic TLS on the initial guest thread. */
    uint8_t tls_allocated[R86_TLS_SLOTS];
    R86Allocation *allocations;
    R86Heap default_heap; /* Its next pointer heads the private heap list. */
    uint32_t heap_serial;
    R86ImportTargets cfg_dynamic_imports;
} R86Process;

int r86_process_init(R86Process *process, const R86PeImage *image, int argc, char **argv);
/* Allocate the current Windows command line in the process ANSI code page. */
uint32_t r86_process_ansi_command_line(R86Process *process);
uint32_t r86_process_ansi_module_name(R86Process *process);
uint32_t r86_process_alloc_environment(R86Process *process);
int r86_process_free_environment(R86Process *process, uint32_t address);
int r86_process_ansi_lead_byte(unsigned byte);
void r86_process_close(R86Process *process);
uint32_t r86_process_alloc(R86Process *process, uint32_t bytes);
uint32_t r86_process_realloc(R86Process *process, uint32_t address, uint32_t bytes);
uint32_t r86_process_alloc_local(R86Process *process, uint32_t bytes);
int r86_process_free_local(R86Process *process, uint32_t address);
uint32_t r86_process_alloc_pages(R86Process *process, uint32_t bytes);
int r86_process_free_pages(R86Process *process, uint32_t address);
uint32_t r86_process_alloc_mapping(R86Process *process, uint32_t bytes);
int r86_process_free_mapping(R86Process *process, uint32_t address);
int r86_process_free(R86Process *process, uint32_t address);
uint32_t r86_process_available(const R86Process *process);
uint8_t *r86_process_span(const R86Process *process, uint32_t va, size_t bytes, int writable);
R86Heap *r86_process_heap(R86Process *process, uint32_t handle);
uint32_t r86_heap_create(R86Process *process, uint32_t initial, uint32_t maximum);
int r86_heap_destroy(R86Process *process, R86Heap *heap);
uint32_t r86_heap_alloc(R86Process *process, R86Heap *heap, uint32_t size, uint32_t flags);
uint32_t r86_heap_realloc(R86Process *process, R86Heap *heap, uint32_t va, uint32_t size, uint32_t flags);
int r86_heap_free(R86Process *process, R86Heap *heap, uint32_t va);
uint32_t r86_heap_size(R86Process *process, const R86Heap *heap, uint32_t va);
void r86_put_u32(uint8_t *p, uint32_t value);
#endif
