#ifndef RIFT86_PLATFORM_INTERNAL_H
#define RIFT86_PLATFORM_INTERNAL_H
#include "platform_bridge.h"
#include <stdbool.h>
#define R86_SYSTEM_DIRECTORY "R:\\Windows\\System32"
typedef enum {
#define SYSTEM(name, argc) R86P_##name,
#define TIME_API SYSTEM
#define TEMP_API SYSTEM
#define FILE_API SYSTEM
#define ENV_API SYSTEM
#include "platform_apis.inc"
#undef ENV_API
#undef TIME_API
#undef TEMP_API
#undef FILE_API
#undef SYSTEM
} R86PlatformOp;

typedef struct {
    R86PlatformBridge *bridge;
    uint32_t a[7]; /* Largest supported signature: CreateFileW. */
    R86PlatformOp operation;
    bool fault;
    uint32_t fault_va;
} R86PlatformCall;

/* Invalid guest spans fault the current import. Validate all inputs and
 * out parameters before performing a host operation with side effects. */
uint8_t *r86_platform_range(R86PlatformCall *call, uint32_t va, size_t bytes, bool write);
uint32_t r86_platform_time(R86PlatformCall *call);
uint32_t r86_platform_temp(R86PlatformCall *call);
uint32_t r86_platform_file(R86PlatformCall *call);
uint32_t r86_platform_file_meta(R86PlatformCall *call);
uint32_t r86_platform_file_handle(R86PlatformCall *call, uint32_t id, uintptr_t *native);
uint32_t r86_platform_system(R86PlatformCall *call);
uint32_t r86_platform_environment(R86PlatformCall *call);
uint32_t r86_platform_copy_module_name(R86PlatformCall *call, uint32_t source, unsigned width);
uint32_t r86_platform_current_id(bool thread);
#endif
