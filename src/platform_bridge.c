#include "platform_internal.h"
#include "pe_bytes.h"
#include <string.h>

typedef struct {
    const char *name;
    unsigned words;
    uint32_t (*invoke)(R86PlatformCall *);
} Export;

static const Export exports[] = {
#define SYSTEM(name, argc) {#name, argc, r86_platform_system},
#define TIME_API(name, argc) {#name, argc, r86_platform_time},
#define TEMP_API(name, argc) {#name, argc, r86_platform_temp},
#define FILE_API(name, argc) {#name, argc, r86_platform_file},
#define ENV_API(name, argc) {#name, argc, r86_platform_environment},
#include "platform_apis.inc"
#undef ENV_API
#undef TIME_API
#undef TEMP_API
#undef FILE_API
#undef SYSTEM
};

uint8_t *r86_platform_range(R86PlatformCall *call, uint32_t va, size_t bytes, bool write)
{
    uint8_t *p = r86_process_span(call->bridge->process, va, bytes, write);
    if (p)
        return p;
    call->fault = true;
    call->fault_va = va;
    return NULL;
}

static const Export *find_export(const char *name)
{
    for (size_t i = 0; i < sizeof exports / sizeof exports[0]; ++i)
        if (!strcmp(name, exports[i].name))
            return &exports[i];
    return NULL;
}

int r86_platform_supported(const char *name)
{
    return find_export(name) != NULL;
}

int r86_platform_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                          uint32_t *argc, uint32_t *value)
{
    const Export *api = find_export(name);
    if (!api) return 0;
    R86PlatformCall call = {.bridge = bridge, .operation = (R86PlatformOp)(api - exports)};
    if (*argc < api->words) {
        *value = args_va;
        return -1;
    }
    if (api->words) {
        const uint8_t *frame = r86_platform_range(&call, args_va, api->words * 4, false);
        if (!frame) {
            *value = args_va;
            return -1;
        }
        for (unsigned j = 0; j < api->words; ++j)
            call.a[j] = pe_u32(frame + j * 4);
    }
    *argc = api->words;
    *value = api->invoke(&call);
    if (call.fault) {
        *value = call.fault_va;
        return -1;
    }
    return 1;
}
