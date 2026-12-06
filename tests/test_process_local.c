#include "process_local.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { BASE = 0x400000 };
static uint8_t bytes[131072];
static R86PeImage image = {.bytes = bytes, .base = BASE, .size = sizeof bytes,
                           .process_rva = 4096, .process_size = 65536};
static R86Process process = {.image = &image, .crt = BASE + 4096};
static R86PlatformBridge platform = {.process = &process};
static R86LocalBridge local = {.platform = &platform};

static uint32_t call(const char *name, uint32_t a, uint32_t b)
{
    uint32_t argc = 7, value = UINT32_MAX;
    r86_put_u32(bytes, a);
    r86_put_u32(bytes + 4, b);
    assert(r86_local_supported(name));
    assert(r86_local_dispatch(&local, name, BASE, &argc, &value) == 1);
    assert(argc == (strstr(name, "Alloc") ? 2u : 1u));
    return value;
}

static void check_fixed(void)
{
    uint32_t p = call("LocalAlloc", 0x40, 19), g = call("GlobalAlloc", 0x40, 3);
    assert(p && g && g != p && !(p & 7) && !(g & 7));
    uint32_t size = call("LocalSize", p, 0);
    assert(size >= 19);
    uint8_t *data = r86_process_span(&process, p, size, 1);
    assert(data);
    for (unsigned i = 0; i < size; ++i) assert(!data[i]);
    memset(data, 0xaa, size);
    assert(!r86_process_free(&process, p));
    assert(!r86_process_realloc(&process, p, 64));
    assert(!r86_process_free_pages(&process, p));
    assert(call("LocalFree", g, 0) == g && platform.last_error == 6);
    assert(call("GlobalLock", g, 0) == g && call("GlobalUnlock", g, 0));
    assert(!call("LocalFree", p, 0));
    assert(call("LocalFree", p, 0) == p && platform.last_error == 6);
    assert(!call("GlobalFree", g, 0) && !call("GlobalFree", 0, 0));
    uint32_t again = call("LocalAlloc", 0x40, 19);
    assert(again);
    data = r86_process_span(&process, again, 19, 0);
    for (unsigned i = 0; i < 19; ++i) assert(!data[i]);
    assert(!call("LocalFree", again, 0));
}

static void check_moveable(void)
{
    uint32_t h = call("GlobalAlloc", 0x42, 16), p = call("GlobalLock", h, 0);
    assert(h && p && h != p);
    assert(call("GlobalSize", h, 0) >= 16 && !call("GlobalSize", p, 0));
    assert(call("GlobalLock", h, 0) == p);
    uint8_t *data = r86_process_span(&process, p, 16, 1);
    assert(data && !data[0]);
    memcpy(data, "editor", 7);
    assert(call("GlobalUnlock", h, 0) == 1);
    assert(!call("GlobalUnlock", h, 0) && platform.last_error == 0);
    assert(!call("GlobalUnlock", h, 0) && platform.last_error == 158);
    assert(call("GlobalLock", h, 0) == p && !memcmp(data, "editor", 7));
    assert(!call("GlobalFree", h, 0)); /* Win32 permits freeing a locked block. */
    assert(!call("GlobalLock", h, 0) && platform.last_error == 6);
    h = call("GlobalAlloc", 2, 0);
    assert(h && !call("GlobalSize", h, 0));
    assert(!call("GlobalLock", h, 0) && platform.last_error == 157);
    assert(!call("GlobalFree", h, 0));
}

static void check_limits(void)
{
    uint32_t free_before = r86_process_available(&process);
    assert(!call("LocalAlloc", 0x40, UINT32_MAX) && platform.last_error == 8);
    assert(!call("GlobalAlloc", 0x42, free_before) && platform.last_error == 8);
    uint32_t h = call("GlobalAlloc", 2, 64), p = call("LocalAlloc", 0, 64);
    assert(h && p && r86_process_available(&process) < free_before);
    assert(!call("LocalSize", p + 8, 0));
    uint32_t argc = 1, value;
    assert(r86_local_dispatch(&local, "LocalAlloc", BASE, &argc, &value) == -1 && value == BASE);
    argc = 7;
    assert(r86_local_dispatch(&local, "GlobalFree", UINT32_MAX, &argc, &value) == -1 && value == UINT32_MAX);
    assert(!r86_local_dispatch(&local, "Other", BASE, &argc, &value));
    r86_local_close(&local);
    assert(!local.blocks && r86_process_available(&process) == free_before);
}

#ifdef _WIN32
static void compare_native(void)
{
    HGLOBAL native = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 17);
    uint32_t guest = call("GlobalAlloc", 0x42, 17);
    assert(native && guest && GlobalSize(native) >= 17 && call("GlobalSize", guest, 0) >= 17);
    const void *bytes = GlobalLock(native);
    uint32_t ptr = call("GlobalLock", guest, 0);
    assert(bytes && ptr && !memcmp(bytes, r86_process_span(&process, ptr, 17, 0), 17));
    assert(GlobalLock(native) == bytes && call("GlobalLock", guest, 0) == ptr);
    assert(GlobalUnlock(native) && call("GlobalUnlock", guest, 0));
    assert(!GlobalUnlock(native) && GetLastError() == NO_ERROR);
    assert(!call("GlobalUnlock", guest, 0) && platform.last_error == 0);
    assert(!GlobalUnlock(native) && GetLastError() == ERROR_NOT_LOCKED);
    assert(!call("GlobalUnlock", guest, 0) && platform.last_error == ERROR_NOT_LOCKED);
    assert(!GlobalFree(native) && !call("GlobalFree", guest, 0));
}
#endif

int main(void)
{
    memset(bytes, 0xcc, sizeof bytes);
    check_fixed();
    check_moveable();
    check_limits();
#ifdef _WIN32
    compare_native();
#endif
    r86_process_close(&process);
    puts("PASS: guest local/global blocks, fixed pointers and moveable handle ownership");
    return 0;
}
