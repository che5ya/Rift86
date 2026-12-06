#ifndef RIFT86_PLATFORM_BRIDGE_H
#define RIFT86_PLATFORM_BRIDGE_H

#include "file_bridge.h"
#include "process.h"

typedef struct {
    const R86PeImage *image;
    R86Process *process;
    R86FileBridge *files;
    uint32_t module_refs[5]; /* Explicit LoadLibrary references for virtual system DLLs. */
    uint32_t disk_access[R86_FILE_HANDLES];
    unsigned closed_streams;
    uint32_t last_error; /* One bridge per executing guest thread. */
    uint64_t created_time, start_kernel_time, start_user_time;
} R86PlatformBridge;

int r86_platform_supported(const char *name);
int r86_platform_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                          uint32_t *argc, uint32_t *value);
#endif
