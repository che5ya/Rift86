#include "process_kernel.h"
#include "platform_internal.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t ram[0x100000];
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

static uint32_t heap_call(const char *name, unsigned count, uint32_t handle,
                          uint32_t flags, uint32_t block, uint32_t size)
{
    r86_put_u32(ram, handle);
    r86_put_u32(ram + 4, flags);
    r86_put_u32(ram + 8, block);
    r86_put_u32(ram + 12, size);
    return invoke(name, count, 1);
}

static void test_process_heap_realloc(void)
{
    uint32_t heap = invoke("GetProcessHeap", 0, 1);
    assert(heap && heap == invoke("GetProcessHeap", 0, 1));
    uint32_t block = heap_call("HeapAlloc", 3, heap, 8, 16, 0);
    uint32_t neighbor = heap_call("HeapAlloc", 3, heap, 0, 16, 0);
    assert(block && neighbor && block != neighbor);
    assert(!memcmp(ram + block - base, (uint8_t[16]){0}, 16));
    memset(ram + block - base, 0x55, 16);
    assert(!heap_call("HeapReAlloc", 4, heap, 0x10, block, 80));
    bridge.last_error = 0x1234;
    assert(!heap_call("HeapReAlloc", 4, heap, 0, block, UINT32_MAX));
    assert(bridge.last_error == 0x1234);
    assert(heap_call("HeapSize", 3, heap, 0, block, 0) == 16);
    uint32_t grown = heap_call("HeapReAlloc", 4, heap, 8, block, 80);
    assert(grown && grown != block);
    for (unsigned i = 0; i < 16; ++i) assert(ram[grown - base + i] == 0x55);
    assert(!memcmp(ram + grown - base + 16, (uint8_t[64]){0}, 64));
    assert(heap_call("HeapSize", 3, heap, 0, grown, 0) == 80);
    assert(heap_call("HeapSize", 3, heap, 0, block, 0) == UINT32_MAX);
    assert(heap_call("HeapReAlloc", 4, heap, 0x10, grown, 1) == grown);
    assert(heap_call("HeapReAlloc", 4, heap, 8, grown, 0) == grown);
    assert(heap_call("HeapFree", 3, heap, 0, grown, 0) == 1);
    assert(heap_call("HeapFree", 3, heap, 0, neighbor, 0) == 1);
    assert(heap_call("HeapFree", 3, heap, 0, 0, 0) == 1);
}

static void test_private_heap_ownership(void)
{
    uint32_t shared = invoke("GetProcessHeap", 0, 1);
    assert(!heap_call("HeapCreate", 3, 0, 8192, 4096, 0));
    uint32_t heap = heap_call("HeapCreate", 3, 1, 0, 4096, 0);
    assert(heap && heap != shared);
    uint32_t before = r86_process_available(&process);
    uint32_t block = heap_call("HeapAlloc", 3, heap, 8, 3500, 0);
    assert(block);
    assert(!heap_call("HeapAlloc", 3, heap, 0, 700, 0));
    assert(!r86_process_free(&process, block));
    assert(!heap_call("HeapFree", 3, shared, 0, block, 0));
    assert(heap_call("HeapSize", 3, heap, 0, block, 0) == 3500);
    assert(heap_call("HeapDestroy", 1, heap, 0, 0, 0) == 1);
    assert(r86_process_available(&process) == before);
    assert(!heap_call("HeapAlloc", 3, heap, 0, 8, 0));
    assert(!heap_call("HeapDestroy", 1, shared, 0, 0, 0));
    uint32_t replacement = heap_call("HeapCreate", 3, 0, 0, 0, 0);
    assert(replacement && replacement != heap);
    assert(heap_call("HeapDestroy", 1, replacement, 0, 0, 0) == 1);
}

static void test_fixed_heap_allocation_limit(void)
{
    uint32_t heap = heap_call("HeapCreate", 3, 0, 0, sizeof ram, 0);
    assert(heap);
    assert(!heap_call("HeapAlloc", 3, heap, 0, 0x7fff8, 0));
    uint32_t block = heap_call("HeapAlloc", 3, heap, 0, 0x70000, 0);
    assert(block && !heap_call("HeapReAlloc", 4, heap, 0, block, 0x7fff8));
    assert(heap_call("HeapSize", 3, heap, 0, block, 0) == 0x70000);
    assert(heap_call("HeapDestroy", 1, heap, 0, 0, 0) == 1);
}

static void test_slist_head(void)
{
    memset(ram + 63, 0x5a, 10);
    r86_put_u32(ram, base + 65);
    assert(invoke("InitializeSListHead", 1, -1) == base + 65);
    assert(ram[64] == 0x5a && ram[71] == 0x5a);
    r86_put_u32(ram, base + 96);
    assert(invoke("InitializeSListHead", 1, -1) == base + 96);
    r86_put_u32(ram, base + 64);
    invoke("InitializeSListHead", 1, 1);
    assert(!memcmp(ram + 64, (uint8_t[8]){0}, 8));
    assert(ram[63] == 0x5a && ram[72] == 0x5a);
}

static void test_thread_name_notification(void)
{
    const uint32_t frame[] = {0x406d1388, 0, 4, base + 160};
    const uint32_t info[] = {0x1000, base + 176, UINT32_MAX, 0};
    for (unsigned i = 0; i < 4; ++i) {
        r86_put_u32(ram + 4*i, frame[i]);
        r86_put_u32(ram + 160 + 4*i, info[i]);
    }
    memcpy(ram + 176, "RenderWorker", sizeof "RenderWorker");
    bridge.last_error = 100;
    assert(!invoke("RaiseException", 4, 1) && bridge.last_error == 100);
    r86_put_u32(ram + 12, base + sizeof ram - 12);
    assert(invoke("RaiseException", 4, -1) == base + sizeof ram - 12);
    r86_put_u32(ram + 12, frame[3]);
    r86_put_u32(ram + 164, base + sizeof ram);
    assert(invoke("RaiseException", 4, -1) == base + sizeof ram);
    r86_put_u32(ram + 164, info[1]);
    r86_put_u32(ram + 4, 1);
    assert(!invoke("RaiseException", 4, 0));
    r86_put_u32(ram + 4, 0);
    r86_put_u32(ram, 0xe06d7363);
    assert(!invoke("RaiseException", 4, 0));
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
    test_process_heap_realloc();
    test_private_heap_ownership();
    test_fixed_heap_allocation_limit();
    test_slist_head();
    test_thread_name_notification();
    r86_process_close(&process);
    puts("PASS: guest virtual pages, critical sections, interlocked arithmetic, TLS and Win32 heaps");
    return 0;
}
