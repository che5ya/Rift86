#include "process_system.h"
#include "pe_bytes.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BASE = 0x400000, ARENA = 128 * 1024, FRAME = 64, OUT = 256 };
static uint8_t ram[4096 + ARENA + 4096];
static R86PlatformBridge platform;

static uint32_t call(const char *name, const uint32_t *args, uint32_t nargs, int status)
{
    for (unsigned i = 0; i < nargs; ++i) r86_put_u32(ram + FRAME + 4 * i, args[i]);
    uint32_t value = UINT32_MAX, count = nargs;
    assert(r86_platform_dispatch(&platform, name, BASE + FRAME, &count, &value) == status);
    assert(count == nargs);
    return value;
}

static void machine(R86Process *p)
{
    uint32_t addr = BASE + OUT;
    uint8_t *dst = ram + OUT;
    memset(dst, 0xff, 36);
    call("GetSystemInfo", &addr, 1, 1);
    assert(pe_u32(dst) == 0 && pe_u32(dst + 4) == 4096);
    assert(pe_u32(dst + 8) == BASE && pe_u32(dst + 12) == BASE + sizeof ram - 1);
    assert(pe_u32(dst + 16) == 1 && pe_u32(dst + 20) == 1);
    assert(pe_u32(dst + 24) == 486 && pe_u32(dst + 28) == 65536 && pe_u32(dst + 32) == 4);

    uint32_t affinity[] = {UINT32_MAX, addr, addr + 4};
    assert(call("GetProcessAffinityMask", affinity, 3, 1) == 1);
    assert(pe_u32(dst) == 1 && pe_u32(dst + 4) == 1);
    affinity[2] = 0;
    r86_put_u32(dst, 1234);
    assert(call("GetProcessAffinityMask", affinity, 3, -1) == 0 && pe_u32(dst) == 1234);
    affinity[0] = 123;
    assert(!call("GetProcessAffinityMask", affinity, 3, 1) && platform.last_error == 6);
    assert(!p->file_apis_oem);
    call("SetFileApisToOEM", NULL, 0, 1);
    assert(p->file_apis_oem);
}

static void memory(R86Process *p)
{
    uint32_t addr = BASE + OUT;
    call("GlobalMemoryStatus", &addr, 1, 1);
    uint32_t before = pe_u32(ram + OUT + 12);
    assert(before == ARENA - R86_CRT_STATIC_BYTES);
    assert(pe_u32(ram + OUT) == 32 && pe_u32(ram + OUT + 8) == sizeof ram);
    uint32_t alloc = r86_process_alloc(p, 512);
    uint32_t pages = r86_process_alloc_pages(p, 1);
    assert(alloc && pages);
    call("GlobalMemoryStatus", &addr, 1, 1);
    uint32_t avail = pe_u32(ram + OUT + 12);
    assert(avail == before - 512 - 4096);
    assert(pe_u32(ram + OUT + 4) == (uint32_t)(100ull * (sizeof ram - avail) / sizeof ram));
    assert(pe_u32(ram + OUT + 20) == avail && pe_u32(ram + OUT + 28) == avail);
    assert(r86_process_free(p, alloc) && r86_process_free_pages(p, pages));
    call("GlobalMemoryStatus", &addr, 1, 1);
    assert(pe_u32(ram + OUT + 12) == before);
}

static void times(void)
{
    uint32_t addr = BASE + OUT;
    uint32_t args[] = {UINT32_MAX, addr, addr + 8, addr + 16, addr + 24};
    assert(call("GetProcessTimes", args, 5, 1) == 1);
    assert(pe_u32(ram + OUT + 4) > 0 && !pe_u32(ram + OUT + 8) && !pe_u32(ram + OUT + 12));
    uint8_t created[8];
    memcpy(created, ram + OUT, 8);
    assert(call("GetProcessTimes", args, 5, 1) == 1 && !memcmp(created, ram + OUT, 8));
    args[4] = 1;
    memset(ram + OUT, 0xab, 32);
    assert(call("GetProcessTimes", args, 5, -1) == 1);
    for (uint32_t i = 0; i < 32; ++i) assert(ram[OUT + i] == 0xab);
    args[0] = 0;
    assert(!call("GetProcessTimes", args, 5, 1) && platform.last_error == 6);
}

int main(void)
{
    R86PeImage image = {.bytes = ram, .base = BASE, .size = sizeof ram, .process_size = ARENA};
    R86Process process = {.image = &image, .crt = BASE + 4096};
    platform = (R86PlatformBridge){.image = &image, .process = &process};
    r86_process_system_start(&platform);
    machine(&process);
    memory(&process);
    times();
    r86_process_close(&process);
    puts("PASS: i386 system data, process times, allocator usage and file API mode");
    return 0;
}
