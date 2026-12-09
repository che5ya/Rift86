#ifndef RIFT86_PLATFORM_HOST_H
#define RIFT86_PLATFORM_HOST_H

#include <stdbool.h>
#include <stdint.h>

uint32_t r86_platform_io(uintptr_t handle, uint8_t *data, uint32_t n, bool write, uint32_t *done);
typedef struct {
    uint64_t created, accessed, modified, size, index;
    uint32_t attributes, volume, links;
} R86FileInfo;

uint32_t r86_platform_info(uintptr_t handle, R86FileInfo *out);
uint32_t r86_platform_set_times(uintptr_t handle, const uint64_t *created,
                                const uint64_t *accessed, const uint64_t *modified);
uint32_t r86_platform_size(uintptr_t handle, uint64_t *out);
uint32_t r86_platform_seek(uintptr_t handle, int64_t offset, uint32_t method, uint64_t *out);
uint32_t r86_platform_truncate(uintptr_t handle);
uint32_t r86_platform_std(unsigned index, uintptr_t *handle);
uint32_t r86_platform_file_type(uintptr_t handle, uint32_t *type);
uint32_t r86_platform_console(uintptr_t handle, uint32_t *mode);
#ifndef _WIN32
struct stat;
void r86_platform_stat_info(int dir, const char *name, int flags, const struct stat *st, R86FileInfo *out);
uint32_t r86_platform_errno(int error);
#endif
#endif
