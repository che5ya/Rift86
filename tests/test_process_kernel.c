#include "process_kernel.h"
#include "platform_internal.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t ram[0x40000];
static const uint32_t base = 0x400000;
static R86PeImage image = {.base = 0x400000, .bytes = ram, .size = sizeof ram,
                           .process_size = sizeof ram, .code_rva = 96, .code_size = 32};
static R86Process process = {.image = &image, .crt = 0x400000};
static R86PlatformBridge bridge = {.process = &process, .image = &image};

static uint32_t invoke(const char *name, unsigned words, int expected)
{
    uint32_t argc = 7, value = 0;
    assert(r86_kernel_dispatch(&bridge, name, base, &argc, &value) == expected);
    assert(argc == words);
    return value;
}

static void virtual_args(uint32_t address, uint32_t size, uint32_t flags)
{
    r86_put_u32(ram, address);
    r86_put_u32(ram + 4, size);
    r86_put_u32(ram + 8, flags);
    r86_put_u32(ram + 12, 4); /* PAGE_READWRITE */
}

static void test_virtual_pages(void)
{
    virtual_args(0, 4097, 0x1000);
    uint32_t first = invoke("VirtualAlloc", 4, 1);
    assert(first && !(first & 65535));
    assert(!r86_process_free(&process, first));
    assert(!r86_process_realloc(&process, first, 16));
    uint8_t *data = r86_process_span(&process, first, 8192, 1);
    assert(data);
    memset(data, 0x77, 8192);
    virtual_args(first + 4096, 0, 0x8000);
    assert(!invoke("VirtualFree", 3, 1) && bridge.last_error == 487);
    virtual_args(first, 0, 0x8000);
    assert(invoke("VirtualFree", 3, 1) == 1);
    assert(!invoke("VirtualFree", 3, 1));
    virtual_args(0, 8192, 0x3000);
    uint32_t reused = invoke("VirtualAlloc", 4, 1);
    /* Check the entire final page after a release + new allocation. */
    assert(reused && !memcmp(r86_process_span(&process, reused, 8192, 0), (uint8_t[8192]){0}, 8192));

    uint32_t crt = r86_process_alloc(&process, 7);
    virtual_args(crt, 0, 0x8000);
    assert(!invoke("VirtualFree", 3, 1) && bridge.last_error == 487);
    assert(r86_process_free(&process, crt));
    virtual_args(0, UINT32_MAX, 0x1000);
    assert(!invoke("VirtualAlloc", 4, 1) && bridge.last_error == 8);
}

static void test_critical_and_interlocked(void)
{
    uint8_t *section = ram + 48;
    r86_put_u32(ram, base + 48);
    invoke("InitializeCriticalSection", 1, 1);
    assert(pe_u32(section + 4) == UINT32_MAX);
    invoke("EnterCriticalSection", 1, 1);
    invoke("EnterCriticalSection", 1, 1);
    assert(pe_u32(section + 8) == 2 && pe_u32(section + 12) == r86_platform_current_id(true));
    invoke("LeaveCriticalSection", 1, 1);
    assert(pe_u32(section + 8) == 1);
    invoke("LeaveCriticalSection", 1, 1);
    assert(pe_u32(section + 4) == UINT32_MAX && pe_u32(section + 12) == 0);
    invoke("DeleteCriticalSection", 1, 1);
    assert(!memcmp(section, (uint8_t[24]){0}, 24));
    r86_put_u32(ram + 48, UINT32_MAX);
    assert(!invoke("InterlockedIncrement", 1, 1) && pe_u32(ram + 48) == 0);
    r86_put_u32(ram, base + 96); /* Protected guest code. */
    assert(invoke("InterlockedIncrement", 1, -1) == base + 96);
    uint32_t argc = 3, va = 0;
    assert(r86_kernel_dispatch(&bridge, "VirtualAlloc", base, &argc, &va) == -1 && va == base);
}

static void test_multiply_divide(void)
{
    const int32_t cases[][4] = {
        {3, 3, 2, 5}, {-3, 3, 2, -5}, {3, 3, -2, -5}, {-3, 3, -2, 5},
        {3, 2, 5, 1}, {4, 2, 5, 2}, {INT32_MAX, 96, 96, INT32_MAX},
        {INT32_MAX, 2, 1, -1}, {1, 1, 0, -1}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        for (unsigned j = 0; j < 3; ++j) r86_put_u32(ram + j * 4, (uint32_t)cases[i][j]);
        assert(invoke("MulDiv", 3, 1) == (uint32_t)cases[i][3]);
    }
}

static void test_critical_spin_and_try_enter(void)
{
    uint8_t *section = ram + 48;
    r86_put_u32(ram, base + 48);
    r86_put_u32(ram + 4, 4000);
    assert(invoke("InitializeCriticalSectionAndSpinCount", 2, 1) == 1);
    assert(pe_u32(section + 4) == UINT32_MAX && pe_u32(section + 20) == 0);
    assert(invoke("TryEnterCriticalSection", 1, 1) == 1);
    assert(invoke("TryEnterCriticalSection", 1, 1) == 1 && pe_u32(section + 8) == 2);
    uint32_t owner = pe_u32(section + 12);
    r86_put_u32(section + 12, owner ^ 1);
    assert(!invoke("TryEnterCriticalSection", 1, 1) && pe_u32(section + 8) == 2);
    r86_put_u32(section + 12, owner);
    invoke("LeaveCriticalSection", 1, 1);
    invoke("LeaveCriticalSection", 1, 1);
    invoke("DeleteCriticalSection", 1, 1);
    assert(invoke("InterlockedDecrement", 1, 1) == UINT32_MAX && pe_u32(section) == UINT32_MAX);
    r86_put_u32(ram, base + 96);
    assert(invoke("InitializeCriticalSectionAndSpinCount", 2, -1) == base + 96);
}

static void test_tls_slots(void)
{
    uint32_t first = invoke("TlsAlloc", 0, 1), second = invoke("TlsAlloc", 0, 1);
    assert(first != UINT32_MAX && second != UINT32_MAX && first != second);
    r86_put_u32(ram, first);
    bridge.last_error = 123;
    assert(!invoke("TlsGetValue", 1, 1) && !bridge.last_error);
    r86_put_u32(ram + 4, 0x12345678);
    assert(invoke("TlsSetValue", 2, 1) == 1);
    assert(invoke("TlsGetValue", 1, 1) == 0x12345678);
    r86_put_u32(ram, second);
    assert(!invoke("TlsGetValue", 1, 1));
    r86_put_u32(ram, first);
    assert(invoke("TlsFree", 1, 1) == 1);
    assert(invoke("TlsAlloc", 0, 1) == first);
    assert(!invoke("TlsGetValue", 1, 1) && !bridge.last_error);
    r86_put_u32(ram, UINT32_MAX);
    assert(!invoke("TlsSetValue", 2, 1) && bridge.last_error == 87);
    assert(!invoke("TlsGetValue", 1, 1) && bridge.last_error == 87);
    assert(!invoke("TlsFree", 1, 1) && bridge.last_error == 87);
}

int main(void)
{
    assert(r86_kernel_supported("VirtualAlloc"));
    assert(!r86_kernel_supported("VirtualProtect"));
    test_virtual_pages();
    test_multiply_divide();
    test_critical_and_interlocked();
    test_critical_spin_and_try_enter();
    test_tls_slots();
    r86_process_close(&process);
    puts("PASS: guest virtual pages, recursive critical sections and InterlockedIncrement");
    return 0;
}
