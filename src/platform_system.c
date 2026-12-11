#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "platform_internal.h"
#include "process_system.h"
#include "pe_bytes.h"

#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#include <unistd.h>
#endif

static uint32_t win_version(void)
{
#ifdef _WIN32
    return GetVersion();
#else
    /* The portable host models the project's Windows RT 8.1 target. */
    return (UINT32_C(9600) << 16) | 0x0306;
#endif
}

static uint32_t version_ex(R86PlatformCall *c)
{
    const uint8_t *first = r86_platform_range(c, c->a[0], 4, false);
    if (!first)
        return 0;
    uint32_t bytes = pe_u32(first);
    if (bytes != 276 && bytes != 284) {
        c->bridge->last_error = 122; /* ERROR_INSUFFICIENT_BUFFER */
        return 0;
    }
    uint8_t *p = r86_platform_range(c, c->a[0], bytes, true);
    if (!p)
        return 0;
#ifdef _WIN32
    OSVERSIONINFOEXW info = {0};
    info.dwOSVersionInfoSize = bytes;
    if (!GetVersionExW((OSVERSIONINFOW *)&info)) {
        c->bridge->last_error = GetLastError();
        return 0;
    }
    memcpy(p, &info, bytes);
#else
    memset(p + 4, 0, bytes - 4);
    r86_put_u32(p + 4, 6);
    r86_put_u32(p + 8, 3);
    r86_put_u32(p + 12, 9600);
    r86_put_u32(p + 16, 2); /* VER_PLATFORM_WIN32_NT */
    if (bytes == 284)
        p[282] = 1; /* VER_NT_WORKSTATION */
#endif
    return 1;
}

uint64_t r86_platform_version_mask(uint64_t mask, uint32_t types, uint8_t condition)
{
#ifdef _WIN32
    return VerSetConditionMask(mask, types, condition);
#else
    for (unsigned bit = 0; bit < 8; ++bit)
        if (types & (1u << bit)) mask |= (uint64_t)(condition & 7) << (3 * bit);
    return mask;
#endif
}

#ifndef _WIN32
static bool version_matches(unsigned op, uint32_t actual, uint32_t wanted)
{
    switch (op) {
    case 1: return actual == wanted;              /* VER_EQUAL */
    case 2: return actual > wanted;               /* VER_GREATER */
    case 3: return actual >= wanted;              /* VER_GREATER_EQUAL */
    case 4: return actual < wanted;               /* VER_LESS */
    case 5: return actual <= wanted;              /* VER_LESS_EQUAL */
    case 6: return (actual & wanted) == wanted;   /* VER_AND */
    case 7: return !wanted || (actual & wanted);  /* VER_OR */
    default: return false;
    }
}

static bool model_version_matches(const uint8_t *data, uint32_t types, uint64_t mask)
{
    const uint32_t actual[] = {3, 6, 9600, 2, 0, 0, 0, 1};
    const uint32_t wanted[] = {pe_u32(data + 8), pe_u32(data + 4), pe_u32(data + 12),
        pe_u32(data + 16), pe_u16(data + 278), pe_u16(data + 276), pe_u16(data + 280), data[282]};
    const unsigned independent[] = {2, 3, 6, 7}; /* Build, platform, suite, product. */
    for (unsigned i = 0; i < sizeof independent / sizeof independent[0]; ++i) {
        unsigned bit = independent[i];
        if ((types & (1u << bit)) && !version_matches((mask >> (3 * bit)) & 7, actual[bit], wanted[bit]))
            return false;
    }
    /* Compare major, minor and service pack in order, stopping at a difference. */
    const unsigned order[] = {1, 0, 5, 4};
    unsigned op = 0;
    for (unsigned i = 0; i < sizeof order / sizeof order[0]; ++i) {
        unsigned bit = order[i];
        if (!(types & (1u << bit))) continue;
        if (!op) op = (mask >> (3 * bit)) & 7;
        if (actual[bit] != wanted[bit]) return version_matches(op, actual[bit], wanted[bit]);
    }
    return !op || version_matches(op, 0, 0);
}
#endif

static uint32_t verify_version(R86PlatformCall *c)
{
    const uint8_t *size = r86_platform_range(c, c->a[0], 4, false);
    if (!size) return 0;
    uint32_t types = c->a[1];
    uint64_t mask = (uint64_t)c->a[3] << 32 | c->a[2];
    if (pe_u32(size) != 284 || !types || (types & ~0xffu) || !mask) {
        c->bridge->last_error = 87; /* ERROR_INVALID_PARAMETER */
        return 0;
    }
    const uint8_t *data = r86_platform_range(c, c->a[0], 284, false);
    if (!data) return 0;
#ifdef _WIN32
    OSVERSIONINFOEXW info;
    _Static_assert(sizeof info == 284, "OSVERSIONINFOEXW layout must match x86");
    memcpy(&info, data, sizeof info);
    if (VerifyVersionInfoW(&info, types, mask)) return 1;
    c->bridge->last_error = GetLastError();
#else
    if (model_version_matches(data, types, mask)) return 1;
    c->bridge->last_error = 1150; /* ERROR_OLD_WIN_VERSION */
#endif
    return 0;
}

static uint64_t count_ticks(bool frequency)
{
#ifdef _WIN32
    LARGE_INTEGER n = {0};
    if (frequency)
        QueryPerformanceFrequency(&n);
    else
        QueryPerformanceCounter(&n);
    return (uint64_t)n.QuadPart;
#else
    if (frequency)
        return UINT64_C(1000000000);
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint32_t)ts.tv_nsec;
#endif
}

static uint32_t tick_count(void)
{
#ifdef _WIN32
    return GetTickCount();
#else
    return (uint32_t)(count_ticks(false) / UINT64_C(1000000));
#endif
}

uint64_t r86_platform_wall_filetime(void)
{
#ifdef _WIN32
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return (uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return 0;
    return UINT64_C(116444736000000000) + (uint64_t)ts.tv_sec * UINT64_C(10000000)
           + (uint32_t)ts.tv_nsec / 100;
#endif
}

static uint32_t write_time(R86PlatformCall *c)
{
    uint8_t *p = r86_platform_range(c, c->a[0], 8, true);
    if (!p)
        return 0;
    bool filetime = c->operation == R86P_GetSystemTimeAsFileTime;
    uint64_t n = filetime ? r86_platform_wall_filetime() : count_ticks(c->operation == R86P_QueryPerformanceFrequency);
    r86_put_u32(p, (uint32_t)n);
    r86_put_u32(p + 4, (uint32_t)(n >> 32));
    return !filetime;
}

static uint32_t compare_time(R86PlatformCall *c)
{
    const uint8_t *a = r86_platform_range(c, c->a[0], 8, false);
    const uint8_t *b = r86_platform_range(c, c->a[1], 8, false);
    if (!a || !b)
        return 0;
    uint64_t x = (uint64_t)pe_u32(a + 4) << 32 | pe_u32(a);
    uint64_t y = (uint64_t)pe_u32(b + 4) << 32 | pe_u32(b);
    return x == y ? 0 : (x < y ? UINT32_MAX : 1);
}

uint32_t r86_platform_copy_module_name(R86PlatformCall *c, uint32_t source, unsigned width)
{
    if (c->a[0] && c->a[0] != c->bridge->image->base) {
        c->bridge->last_error = 126; /* ERROR_MOD_NOT_FOUND */
        return 0;
    }
    uint32_t n = 0, limit = c->a[2];
    while (n < limit) {
        const uint8_t *p = r86_platform_range(c, source + width * n, width, false);
        if (!p) return 0;
        if (!(width == 2 ? pe_u16(p) : *p)) break;
        ++n;
    }
    if (n == limit) c->bridge->last_error = 122;
    uint32_t units = n == limit ? n : n + 1;
    if (!units) return 0;
    size_t bytes = (size_t)units * width;
    uint8_t *out = r86_platform_range(c, c->a[1], bytes, true);
    if (!out) return 0;
    const uint8_t *in = r86_platform_range(c, source, bytes, false);
    if (!in) return 0;
    memmove(out, in, bytes - width);
    memset(out + bytes - width, 0, width);
    return n;
}

uint32_t r86_platform_current_id(bool thread)
{
#ifdef _WIN32
    return thread ? GetCurrentThreadId() : GetCurrentProcessId();
#else
    return (uint32_t)(thread ? gettid() : getpid());
#endif
}

static uint32_t expand_environment(R86PlatformCall *c)
{
    /* The guest process begins with an empty environment and offers no Win32
     * environment mutation API. Every %name% therefore remains literal. */
    uint32_t source = c->a[0], dest = c->a[1], units = 0;
    if (!source) { c->bridge->last_error = 87; return 0; }
    const uint8_t *in = r86_platform_range(c, source, 2, false);
    if (!in) return 0;
    const uint8_t *ch = in;
    while (pe_u16(ch)) {
        ++units;
        ch = r86_platform_range(c, source + 2 * units, 2, false);
        if (!ch) return 0;
    }
    ++units;
    if (!dest || c->a[2] < units) return units;
    size_t bytes = 2u * units;
    uint8_t *out = r86_platform_range(c, dest, bytes, true);
    if (!out) return 0;
    memmove(out, in, bytes);
    return units; /* Includes the terminating WCHAR. */
}

static uint32_t windows_directory(R86PlatformCall *c, bool system)
{
    /* Both directory names resolve inside the runner's virtual R: drive. */
    const char *path = system ? R86_SYSTEM_DIRECTORY : "R:\\Windows";
    const uint32_t units = (uint32_t)strlen(path) + 1;
    if (c->a[1] < units) return units;
    uint8_t *out = r86_platform_range(c, c->a[0], 2 * units, true);
    if (!out) return 0;
    for (uint32_t i = 0; i < units; ++i) {
        out[2 * i] = (uint8_t)path[i];
        out[2 * i + 1] = 0;
    }
    return units - 1;
}

uint32_t r86_platform_system(R86PlatformCall *c)
{
    switch (c->operation) {
    case R86P_GetSystemInfo: case R86P_GetProcessAffinityMask:
    case R86P_GlobalMemoryStatus: case R86P_GlobalMemoryStatusEx: case R86P_GetProcessTimes:
    case R86P_SetFileApisToOEM:
        return r86_process_system(c);
    case R86P_GetCurrentProcess: return UINT32_MAX;
    case R86P_GetCurrentProcessId: return r86_platform_current_id(false);
    case R86P_GetCurrentThreadId: return c->bridge->thread_id ? c->bridge->thread_id : r86_platform_current_id(true);
    case R86P_GetLastError: return c->bridge->last_error;
    case R86P_SetLastError: c->bridge->last_error = c->a[0]; return 0;
    case R86P_GetTickCount: return tick_count();
    case R86P_QueryPerformanceCounter: case R86P_QueryPerformanceFrequency:
    case R86P_GetSystemTimeAsFileTime: return write_time(c);
    case R86P_CompareFileTime: return compare_time(c);
    case R86P_IsProcessorFeaturePresent:
        /* The guest CPU implements integer instructions, no SIMD/XSAVE. */
        return 0;
    case R86P_GetVersion: return win_version();
    case R86P_GetVersionExW: return version_ex(c);
    case R86P_VerifyVersionInfoW: return verify_version(c);
    case R86P_GetCommandLineW: return c->bridge->process->command_line_w;
    case R86P_GetEnvironmentStringsW: return r86_process_alloc_environment(c->bridge->process);
    case R86P_FreeEnvironmentStringsW:
        if (r86_process_free_environment(c->bridge->process, c->a[0])) return 1;
        c->bridge->last_error = 87;
        return 0;
    case R86P_ExpandEnvironmentStringsW: return expand_environment(c);
    case R86P_GetModuleFileNameW:
        return r86_platform_copy_module_name(c, c->bridge->process->module_name_w, 2);
    case R86P_GetWindowsDirectoryW: return windows_directory(c, false);
    case R86P_GetSystemDirectoryW: return windows_directory(c, true);
    default: return 0;
    }
}
