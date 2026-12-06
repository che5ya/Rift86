#ifndef RIFT86_PLATFORM_DISK_INTERNAL_H
#define RIFT86_PLATFORM_DISK_INTERNAL_H

#include "platform_path.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef struct {
    WCHAR path[R86_PATH_UNITS];
    HANDLE dirs[R86_PATH_UNITS / 2];
    size_t count;
} R86DiskParent;
#else
typedef struct {
    int dir;
    char leaf[3 * R86_PATH_UNITS + 1];
} R86DiskParent;
#endif

uint32_t r86_disk_locate(R86DiskParent *parent, const R86GuestPath *path);
void r86_disk_release(R86DiskParent *parent);
#endif
