#ifndef RIFT86_FILE_BRIDGE_H
#define RIFT86_FILE_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

enum { R86_FILE_HANDLES = 16 };

typedef struct {
    uintptr_t native; /* Kept on the host. The guest receives only the ID. */
    uint32_t id;
} R86FileHandle;

typedef struct {
    uint8_t *bytes;
    size_t size;
    uint32_t base;
    uint32_t code_rva, code_size; /* Guest code is read-only. */
    R86FileHandle handles[R86_FILE_HANDLES];
} R86FileBridge;

int r86_file_valid_leaf(const uint16_t *name, size_t length);
void r86_file_bridge_init(R86FileBridge *bridge, uint8_t *bytes, size_t size, uint32_t base);
void r86_file_bridge_close(R86FileBridge *bridge);

/* The engine bounds the argument frame and restores the stdcall stack.
 * A return of -1 reports a guest memory fault in *value, 0 an unknown target,
 * and 1 an API return in *value with the actual number of argument DWORDs.
 */
int r86_file_dispatch(void *context, uint32_t target, uint32_t args_va,
                      uint32_t *argc, uint32_t *value);

#endif
