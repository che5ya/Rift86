#include "platform_internal.h"
#include "pe_bytes.h"

#include <string.h>

/* The guest runs with an empty environment on every host. */
static uint32_t string_units(R86PlatformCall *c, unsigned width)
{
    uint64_t address = c->a[0];
    if (!address) {
        c->bridge->last_error = 87; /* ERROR_INVALID_PARAMETER */
        return 0;
    }
    for (uint32_t units = 1; ; ++units, address += width) {
        uint32_t va = address <= UINT32_MAX ? (uint32_t)address : 0;
        const uint8_t *ch = r86_platform_range(c, va, width, false);
        if (!ch) return 0;
        if (!(width == 2 ? pe_u16(ch) : *ch)) return units;
    }
}

static uint32_t get_variable(R86PlatformCall *c, unsigned width)
{
    if (string_units(c, width))
        c->bridge->last_error = 203; /* ERROR_ENVVAR_NOT_FOUND */
    return 0;
}

static uint32_t expand_environment(R86PlatformCall *c)
{
    /* Every percent-delimited variable reference remains literal. */
    uint32_t units = string_units(c, 2);
    if (!units || !c->a[1] || c->a[2] < units) return units;
    size_t bytes = (size_t)units * 2;
    uint8_t *out = r86_platform_range(c, c->a[1], bytes, true);
    if (!out) return 0;
    const uint8_t *in = r86_platform_range(c, c->a[0], bytes, false);
    if (!in) return 0;
    memmove(out, in, bytes);
    return units;
}

uint32_t r86_platform_environment(R86PlatformCall *c)
{
    switch (c->operation) {
    case R86P_GetEnvironmentStringsW: return r86_process_alloc_environment(c->bridge->process);
    case R86P_FreeEnvironmentStringsW:
        if (r86_process_free_environment(c->bridge->process, c->a[0])) return 1;
        c->bridge->last_error = 87;
        return 0;
    case R86P_ExpandEnvironmentStringsW: return expand_environment(c);
    case R86P_GetEnvironmentVariableA: return get_variable(c, 1);
    case R86P_GetEnvironmentVariableW: return get_variable(c, 2);
    default: return 0;
    }
}
