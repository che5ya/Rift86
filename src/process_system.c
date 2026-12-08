/* Serialize Win32 SYSTEM_INFO, MEMORYSTATUS and FILETIME for an i386 guest.
 * The guest has one scalar family-4 CPU and one bounded process arena. */
#include "process_system.h"
#include "pe_bytes.h"
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/resource.h>
#include <sys/time.h>
#endif

static int cpu_times(uint64_t *kernel, uint64_t *user)
{
#ifdef _WIN32
    FILETIME created, exited, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &k, &u)) return 0;
    *kernel = ((uint64_t)k.dwHighDateTime << 32) | k.dwLowDateTime;
    *user = ((uint64_t)u.dwHighDateTime << 32) | u.dwLowDateTime;
#else
    struct rusage usage;
    if (getrusage(RUSAGE_SELF, &usage)) return 0;
    *kernel = (uint64_t)usage.ru_stime.tv_sec * 10000000 + (uint64_t)usage.ru_stime.tv_usec * 10;
    *user = (uint64_t)usage.ru_utime.tv_sec * 10000000 + (uint64_t)usage.ru_utime.tv_usec * 10;
#endif
    return 1;
}

void r86_process_system_start(R86PlatformBridge *bridge)
{
    /* The runner hosts a single guest. Subtract CPU time spent before entry. */
    if (cpu_times(&bridge->start_kernel_time, &bridge->start_user_time))
        bridge->created_time = r86_platform_wall_filetime();
}

static uint32_t process_times(R86PlatformCall *c)
{
    uint64_t k, u;
    R86PlatformBridge *b = c->bridge;
    if (!b->created_time || !cpu_times(&k, &u)) {
        b->last_error = 31; /* ERROR_GEN_FAILURE */
        return 0;
    }
    uint8_t *out[4];
    for (unsigned i = 0; i < 4; ++i) {
        out[i] = r86_platform_range(c, c->a[i + 1], 8, true);
        if (!out[i]) return 0;
    }
    /* No exit FILETIME exists while the guest process is still running. */
    uint64_t times[] = {b->created_time, 0, k - b->start_kernel_time, u - b->start_user_time};
    for (unsigned i = 0; i < 4; ++i) {
        r86_put_u32(out[i], (uint32_t)times[i]);
        r86_put_u32(out[i] + 4, (uint32_t)(times[i] >> 32));
    }
    return 1;
}

static uint32_t system_info(R86PlatformCall *c)
{
    uint8_t *p = r86_platform_range(c, c->a[0], 36, true);
    if (!p) return 0;
    const R86PeImage *im = c->bridge->image;
    memset(p, 0, 36);                    /* PROCESSOR_ARCHITECTURE_INTEL */
    r86_put_u32(p + 4, 4096);            /* page size */
    r86_put_u32(p + 8, im->base);
    r86_put_u32(p + 12, (uint32_t)((uint64_t)im->base + im->size - 1));
    r86_put_u32(p + 16, 1);              /* active mask */
    r86_put_u32(p + 20, 1);              /* CPUs */
    r86_put_u32(p + 24, 486);            /* PROCESSOR_INTEL_486 */
    r86_put_u32(p + 28, 65536);          /* VirtualAlloc granularity */
    r86_put_u32(p + 32, 4);              /* 16-bit level and revision (0) */
    return 0;
}

static uint32_t memory_status(R86PlatformCall *c)
{
    uint8_t *p = r86_platform_range(c, c->a[0], 32, true);
    if (!p) return 0;
    /* No host RAM or swap is exposed. The guest's commit limit and virtual
     * and physical totals coincide, with the same allocatable free bytes. */
    uint32_t total = (uint32_t)c->bridge->image->size;
    uint32_t avail = r86_process_available(c->bridge->process);
    r86_put_u32(p, 32);
    r86_put_u32(p + 4, total ? (uint32_t)(100ull * (total - avail) / total) : 0);
    for (unsigned i = 8; i < 32; i += 8) {
        r86_put_u32(p + i, total);
        r86_put_u32(p + i + 4, avail);
    }
    return 0;
}

static uint32_t memory_status_ex(R86PlatformCall *c)
{
    const uint8_t *size = r86_platform_range(c, c->a[0], 4, false);
    if (!size) return 0;
    if (pe_u32(size) != 64) { c->bridge->last_error = 87; return 0; }
    uint8_t *out = r86_platform_range(c, c->a[0], 64, true);
    if (!out) return 0;
    memset(out, 0, 64);
    uint32_t total = (uint32_t)c->bridge->image->size;
    uint32_t avail = r86_process_available(c->bridge->process);
    r86_put_u32(out, 64);
    r86_put_u32(out + 4, total ? (uint32_t)(100ull * (total - avail) / total) : 0);
    for (unsigned i = 8; i < 56; i += 16) {
        r86_put_u32(out + i, total);
        r86_put_u32(out + i + 8, avail);
    }
    return 1;
}

uint32_t r86_process_system(R86PlatformCall *c)
{
    switch (c->operation) {
    case R86P_GetSystemInfo: return system_info(c);
    case R86P_GlobalMemoryStatus: return memory_status(c);
    case R86P_GlobalMemoryStatusEx: return memory_status_ex(c);
    case R86P_SetFileApisToOEM:
        c->bridge->process->file_apis_oem = 1;
        return 0;
    case R86P_GetProcessTimes: case R86P_GetProcessAffinityMask: {
        /* Current-process pseudohandle is the only process handle issued. */
        if (c->a[0] != UINT32_MAX) {
            c->bridge->last_error = 6; /* ERROR_INVALID_HANDLE */
            return 0;
        }
        if (c->operation == R86P_GetProcessTimes) return process_times(c);
        uint8_t *process = r86_platform_range(c, c->a[1], 4, true);
        if (!process) return 0;
        uint8_t *system = r86_platform_range(c, c->a[2], 4, true);
        if (!system) return 0;
        r86_put_u32(process, 1);
        r86_put_u32(system, 1);
        return 1;
    }
    default: return 0;
    }
}
