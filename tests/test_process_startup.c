#include "process_startup.h"
#include "pe_bytes.h"
#include "platform_handles.h"
#include "platform_host.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <pthread.h>
#endif

enum { BASE = 0x400000, ATOM = 512 };
static uint8_t storage[1025];
/* Guest alignment and host alignment can differ. */
static R86PeImage image = {.base = BASE, .bytes = storage + 1, .size = 1024,
                           .code_rva = 800, .code_size = 12};
static R86Process process = {.image = &image};
static R86PlatformBridge bridge = {.process = &process};

static uint32_t call(const char *name, unsigned slot, uint32_t words, int status)
{
    uint32_t argc = 7, value = 0;
    assert(r86_startup_supported(name));
    assert(r86_startup_dispatch(&bridge, name, BASE + slot, &argc, &value) == status);
    assert(argc == words);
    return value;
}

static void check_startup(void)
{
    uint8_t *out = image.bytes + 32;
    for (unsigned wide = 0; wide < 2; ++wide) {
        const char *name = wide ? "GetStartupInfoW" : "GetStartupInfoA";
        memset(out - 1, 0xcc, 70);
        r86_put_u32(image.bytes, BASE + 32);
        call(name, 0, 1, 1);
        assert(pe_u32(out) == 68 && (pe_u32(out + 44) & 0x100));
        assert(!pe_u32(out + 4) && !pe_u32(out + 8) && !pe_u32(out + 12));
        assert(!pe_u16(out + 50) && !pe_u32(out + 52));
        assert(out[-1] == 0xcc && out[68] == 0xcc);
        for (unsigned i = 0; i < 3; ++i) {
            uintptr_t native;
            uint32_t expected = r86_platform_std(i, &native) ? 0 : R86_STDIN_HANDLE + i;
            assert(pe_u32(out + 56 + 4 * i) == expected);
        }
        r86_put_u32(image.bytes, BASE + 1024 - 67);
        assert(call(name, 0, 1, -1) == BASE + 1024 - 67);
        r86_put_u32(image.bytes, BASE + 800 - 4);
        assert(call(name, 0, 1, -1) == BASE + 800 - 4);
    }
}

static uint32_t cas(unsigned slot, uint32_t next, uint32_t expected)
{
    uint8_t *args = image.bytes + slot;
    r86_put_u32(args, BASE + ATOM);
    r86_put_u32(args + 4, next);
    r86_put_u32(args + 8, expected);
    return call("InterlockedCompareExchange", slot, 3, 1);
}

static void check_interlocked(void)
{
    uint8_t *cell = image.bytes + ATOM;
    r86_put_u32(cell, 0x80000001);
    assert(cas(0, 12, 7) == 0x80000001 && pe_u32(cell) == 0x80000001);
    assert(cas(0, 12, 0x80000001) == 0x80000001 && pe_u32(cell) == 12);
    r86_put_u32(image.bytes + 4, UINT32_MAX);
    assert(call("InterlockedExchange", 0, 2, 1) == 12 && pe_u32(cell) == UINT32_MAX);
    r86_put_u32(image.bytes, BASE + ATOM + 1);
    assert(call("InterlockedCompareExchange", 0, 3, -1) == BASE + ATOM + 1);
    assert(pe_u32(cell) == UINT32_MAX);
    r86_put_u32(image.bytes, BASE + 800);
    assert(call("InterlockedExchange", 0, 2, -1) == BASE + 800);
    uint32_t argc = 2, value;
    assert(r86_startup_dispatch(&bridge, "InterlockedCompareExchange", BASE, &argc, &value) == -1);
    assert(value == BASE);
    assert(!r86_startup_supported("Other"));
    assert(!r86_startup_dispatch(&bridge, "Other", BASE, &argc, &value));
}

static void check_process_modes(void)
{
    uint32_t previous = call("GetErrorMode", 0, 0, 1);
    r86_put_u32(image.bytes, 0x8001);
    assert(call("SetErrorMode", 0, 1, 1) == previous);
    assert((call("GetErrorMode", 0, 0, 1) & ~UINT32_C(4)) == 0x8001);
    r86_put_u32(image.bytes, 0);
    assert((call("SetErrorMode", 0, 1, 1) & ~UINT32_C(4)) == 0x8001);

    r86_put_u32(image.bytes, BASE + 800);
    assert(call("SetUnhandledExceptionFilter", 0, 1, 1) == 0);
    r86_put_u32(image.bytes, BASE + 811);
    assert(call("SetUnhandledExceptionFilter", 0, 1, 1) == BASE + 800);
    r86_put_u32(image.bytes, BASE + 812);
    assert(call("SetUnhandledExceptionFilter", 0, 1, -1) == BASE + 812);
    r86_put_u32(image.bytes, BASE + 799);
    assert(call("SetUnhandledExceptionFilter", 0, 1, -1) == BASE + 799);

    R86Process second = {.image = &image};
    R86PlatformBridge other = {.process = &second};
    uint32_t argc = 1, value = 0;
    r86_put_u32(image.bytes, 0);
    assert(r86_startup_dispatch(&other, "SetUnhandledExceptionFilter", BASE, &argc, &value) == 1);
    assert(!value && argc == 1);
    r86_put_u32(image.bytes, 4);
    assert(r86_startup_dispatch(&other, "SetErrorMode", BASE, &argc, &value) == 1);
    assert(value == previous);
    r86_put_u32(image.bytes, 0);
    assert(r86_startup_dispatch(&other, "SetErrorMode", BASE, &argc, &value) == 1 && value == 4);
    assert(r86_startup_dispatch(&other, "GetErrorMode", BASE, &argc, &value) == 1 && value == 4 && !argc);
    assert(call("GetErrorMode", 0, 0, 1) == (previous & 4));
    assert(call("SetUnhandledExceptionFilter", 0, 1, 1) == BASE + 811);
    assert(call("SetUnhandledExceptionFilter", 0, 1, 1) == 0);
}

#ifndef _WIN32
static void *count(void *context)
{
    unsigned slot = *(unsigned *)context;
    uint32_t current = 0;
    for (unsigned i = 0; i < 10000; ++i) {
        for (;;) {
            uint32_t seen = cas(slot, current + 1, current);
            if (seen == current) {
                ++current;
                break;
            }
            current = seen;
        }
    }
    return NULL;
}

static void check_contention(void)
{
    enum { THREADS = 4 };
    pthread_t threads[THREADS];
    unsigned slots[THREADS];
    r86_put_u32(image.bytes + ATOM, 0);
    for (unsigned i = 0; i < THREADS; ++i) {
        slots[i] = 128 + 16 * i;
        assert(!pthread_create(&threads[i], NULL, count, &slots[i]));
    }
    for (unsigned i = 0; i < THREADS; ++i) assert(!pthread_join(threads[i], NULL));
    assert(pe_u32(image.bytes + ATOM) == THREADS * 10000);
}
#endif

int main(void)
{
    check_startup();
    check_interlocked();
    check_process_modes();
#ifndef _WIN32
    check_contention();
#endif
    puts("PASS: x86 STARTUPINFO, stdcall frames, interlocked exchanges, exception filters and error modes");
    return 0;
}
