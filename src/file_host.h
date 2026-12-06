#ifndef RIFT86_FILE_HOST_H
#define RIFT86_FILE_HOST_H

#include <stdint.h>

enum { R86_LEAF_UNITS = 255 };

#ifndef _WIN32
void r86_host_encode_path(const uint16_t *name, char *out);
#endif

/* name is a checked, NUL-terminated UTF-16 leaf relative to the runner. */
int r86_host_create(const uint16_t *name, uintptr_t *handle);
int r86_host_write(uintptr_t handle, const uint8_t *bytes, uint32_t size, uint32_t *written);
int r86_host_close(uintptr_t handle);

#endif
