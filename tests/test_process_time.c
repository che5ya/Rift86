#define _POSIX_C_SOURCE 200809L
#include "platform_bridge.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

static uint8_t bytes[256];
static const R86PeImage image = {.bytes=bytes, .size=sizeof bytes, .base=0x400000};
static R86Process process = {.image=&image};
static R86PlatformBridge platform = {.image=&image, .process=&process};

static uint32_t call(const char *name, unsigned to, unsigned n)
{
    uint32_t words = n, value = 0;
    r86_put_u32(bytes, image.base + 32);
    r86_put_u32(bytes + 4, image.base + to);
    r86_put_u32(bytes + 8, image.base + 86);
    assert(r86_platform_dispatch(&platform, name, image.base, &words, &value) == 1);
    assert(n == words);
    return value;
}

static uint64_t at(unsigned off)
{
    return (uint64_t)pe_u32(bytes + off + 4) << 32 | pe_u32(bytes + off);
}

static void set_ticks(uint64_t ticks)
{
    r86_put_u32(bytes + 32, (uint32_t)ticks);
    r86_put_u32(bytes + 36, (uint32_t)(ticks >> 32));
}

int main(void)
{
    assert(!setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1));
    tzset();
    /* Midnight UTC on 2024-01-01 and 2024-07-01. */
    const unsigned epochs[] = {1704067200,1719792000};
    for (unsigned i = 0; i < 2; ++i) {
        uint64_t utc = (UINT64_C(11644473600) + epochs[i])*10000000 + 1234567;
        set_ticks(utc);
        assert(call("FileTimeToSystemTime", 64, 2) == 1);
        assert(pe_u16(bytes+64) == 2024 && pe_u16(bytes+66) == 1 + 6*i && pe_u16(bytes+78) == 123);
        assert(call("FileTimeToLocalFileTime", 64, 2) == 1);
        uint64_t local = utc - (5-i)*UINT64_C(36000000000);
        assert(at(64) == local);
        set_ticks(local);
        assert(call("LocalFileTimeToFileTime", 64, 2) == 1 && at(64) == utc);
        set_ticks(utc);
        assert(call("FileTimeToDosDateTime", 84, 3) == 1);
        assert(pe_u16(bytes+84) == ((44 << 9) | ((1 + 6*i) << 5) | 1));
        assert(pe_u16(bytes+86) == 0);
    }
    set_ticks(0);
    assert(!call("FileTimeToDosDateTime", 84, 3) && platform.last_error == 87);
    puts("PASS: UTC and local FILETIME, summer and winter offsets, DOS date range");
    return 0;
}
