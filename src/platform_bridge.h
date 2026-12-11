#ifndef RIFT86_PLATFORM_BRIDGE_H
#define RIFT86_PLATFORM_BRIDGE_H

#include "file_bridge.h"
#include "process.h"

enum { R86_PATH_UNITS = 260 };

typedef struct {
    const R86PeImage *image;
    R86Process *process;
    R86FileBridge *files;
    uint16_t current_dir[R86_PATH_UNITS]; /* Components inside the R:\ mount; empty at its root. */
    uint32_t module_refs[11]; /* Explicit LoadLibrary references for virtual system DLLs. */
    uint32_t disk_access[R86_FILE_HANDLES];
    unsigned closed_streams;
    struct R86LoadedResource *resources; /* Numeric resources issued by this guest module. */
    uint32_t last_error; /* Saved and restored when a guest thread yields. */
    uint16_t temp_serial;
    uint32_t *thread_tls;
    uint32_t thread_id;
    void *thread_context;
    int (*thread_pause)(void *context, uint32_t milliseconds);
    void (*thread_clear_tls)(void *context, uint32_t slot);
    uint64_t created_time, start_kernel_time, start_user_time;
} R86PlatformBridge;

int r86_platform_supported(const char *name);
uint64_t r86_platform_version_mask(uint64_t mask, uint32_t types, uint8_t condition);
int r86_platform_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                          uint32_t *argc, uint32_t *value);
#endif
