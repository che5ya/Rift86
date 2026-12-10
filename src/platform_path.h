#ifndef RIFT86_PLATFORM_PATH_H
#define RIFT86_PLATFORM_PATH_H
#include "platform_internal.h"
#include "platform_host.h"

typedef struct {
    uint16_t name[R86_PATH_UNITS]; /* Normalized relative components separated by backslashes. */
} R86GuestPath;

uint32_t r86_platform_path(R86PlatformCall *call, uint32_t va, R86GuestPath *path);
uint32_t r86_platform_full_path(R86PlatformCall *call);
uint32_t r86_platform_find_path(R86PlatformCall *call);

uint32_t r86_platform_search_path(R86PlatformCall *call, uint32_t va, R86GuestPath *path);
uint32_t r86_platform_open_dir(const R86GuestPath *dir, uintptr_t *handle);

typedef struct {
    uint32_t access, share, creation, attributes;
    uint32_t success_error; /* OPEN_ALWAYS/CREATE_ALWAYS on an existing file. */
    uintptr_t handle; /* Output native handle; retained by the calling bridge. */
} R86CreateFile;

uint32_t r86_platform_open(const R86GuestPath *path, R86CreateFile *file);
uint32_t r86_platform_long_name(const R86GuestPath *path, R86GuestPath *out);
uint32_t r86_platform_attributes(const R86GuestPath *path, uint32_t *attributes);
uint32_t r86_platform_attributes_ex(const R86GuestPath *path, R86FileInfo *out);
uint32_t r86_platform_mkdir(const R86GuestPath *path);
uint32_t r86_disk_move(const R86GuestPath *from, const R86GuestPath *to, uint32_t flags);
uint32_t r86_disk_remove(const R86GuestPath *path, bool directory);
uint32_t r86_disk_set_attributes(const R86GuestPath *path, uint32_t attrs);
#endif
