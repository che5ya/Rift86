#include "process_kernel.h"
#include "platform_internal.h"
#include "pe_bytes.h"

#include <string.h>

enum { INITIALIZE, INITIALIZE_SPIN, ENTER, TRY_ENTER, LEAVE, DELETE_SECTION,
       INCREMENT, DECREMENT, SLIST_INIT, ALLOCATE, RELEASE, MUL_DIV, TLS_ALLOC, TLS_FREE, TLS_GET, TLS_SET,
       HEAP_PROCESS, HEAP_CREATE, HEAP_DESTROY, HEAP_ALLOC, HEAP_REALLOC, HEAP_FREE, HEAP_SIZE,
       RAISE_EXCEPTION };
static const struct { const char *name; unsigned words; } exports[] = {
    [INITIALIZE] = {"InitializeCriticalSection", 1},
    [INITIALIZE_SPIN] = {"InitializeCriticalSectionAndSpinCount", 2},
    [ENTER] = {"EnterCriticalSection", 1},
    [TRY_ENTER] = {"TryEnterCriticalSection", 1},
    [LEAVE] = {"LeaveCriticalSection", 1},
    [DELETE_SECTION] = {"DeleteCriticalSection", 1},
    [INCREMENT] = {"InterlockedIncrement", 1},
    [DECREMENT] = {"InterlockedDecrement", 1},
    [SLIST_INIT] = {"InitializeSListHead", 1},
    [ALLOCATE] = {"VirtualAlloc", 4},
    [RELEASE] = {"VirtualFree", 3}, [MUL_DIV] = {"MulDiv", 3},
    [TLS_ALLOC] = {"TlsAlloc", 0}, [TLS_FREE] = {"TlsFree", 1},
    [TLS_GET] = {"TlsGetValue", 1}, [TLS_SET] = {"TlsSetValue", 2},
    [HEAP_PROCESS] = {"GetProcessHeap", 0}, [HEAP_CREATE] = {"HeapCreate", 3},
    [HEAP_DESTROY] = {"HeapDestroy", 1}, [HEAP_ALLOC] = {"HeapAlloc", 3},
    [HEAP_REALLOC] = {"HeapReAlloc", 4}, [HEAP_FREE] = {"HeapFree", 3}, [HEAP_SIZE] = {"HeapSize", 3},
    [RAISE_EXCEPTION] = {"RaiseException", 4}
};

static int fault(uint32_t *value, uint32_t va)
{
    *value = va;
    return -1;
}

static int initialize_slist(R86Process *process, uint32_t address, uint32_t *value)
{
    /* The IA-32 SLIST_HEADER is an aligned pair of DWORDs. */
    uint8_t *head = r86_process_span(process, address, 8, 1);
    if ((address & 7) || !head) return fault(value, address);
    memset(head, 0, 8);
    return 1;
}

static int debugger_thread_name(R86Process *process, const uint8_t *args, uint32_t *value)
{
    /* Legacy Visual C++ debugger notification. The payload stays in guest
     * memory and has no effect on execution outside a debugger. */
    if (pe_u32(args) != UINT32_C(0x406d1388) || pe_u32(args + 4) || pe_u32(args + 8) != 4)
        return 0;
    uint32_t address = pe_u32(args + 12);
    const uint8_t *info = r86_process_span(process, address, 16, 0);
    if (!info) return fault(value, address);
    if (pe_u32(info) != 0x1000 || pe_u32(info + 12)) return 0;
    uint32_t name = pe_u32(info + 4);
    return r86_process_span(process, name, 1, 0) ? 1 : fault(value, name);
}

static void virtual_memory(R86PlatformBridge *b, unsigned op, const uint8_t *args,
                           uint32_t *value)
{
    uint32_t address = pe_u32(args), size = pe_u32(args + 4), flags = pe_u32(args + 8);
    *value = 0;
    if (op == RELEASE) {
        if (flags != 0x8000 || size) /* MEM_RELEASE takes the base and size zero. */
            b->last_error = 87;
        else if (r86_process_free_pages(b->process, address))
            *value = 1;
        else
            b->last_error = 487; /* ERROR_INVALID_ADDRESS */
        return;
    }
    if (address) {
        b->last_error = 487; /* Fixed-address reservations are not provided. */
    } else if (!size || (flags != 0x1000 && flags != 0x3000) || pe_u32(args + 12) != 4) {
        b->last_error = 87;
    } else {
        *value = r86_process_alloc_pages(b->process, size);
        if (!*value)
            b->last_error = 8; /* ERROR_NOT_ENOUGH_MEMORY */
    }
}

/* RTL_CRITICAL_SECTION on i386 has six DWORDs; the publicly visible ownership
 * and recursion fields track nested entry on the executing guest thread. */
static int critical_section(R86PlatformBridge *bridge, unsigned op, uint8_t *section)
{
    bool init = op == INITIALIZE || op == INITIALIZE_SPIN;
    uint32_t depth = pe_u32(section + 8);
    if (!init && (pe_u32(section + 4) != depth - 1 || (op == DELETE_SECTION && depth)))
        return -1;
    if (init || op == DELETE_SECTION) {
        /* Windows ignores the spin count on a single-processor system. */
        memset(section, 0, 24);
        if (init)
            r86_put_u32(section + 4, UINT32_MAX); /* Unlocked LockCount. */
        return 1;
    }
    uint32_t owner = pe_u32(section + 12);
    uint32_t current = bridge->thread_id ? bridge->thread_id : r86_platform_current_id(true);
    if (op == ENTER || op == TRY_ENTER) {
        while (depth && owner != current) {
            if (op == TRY_ENTER) return 0;
            if (!bridge->thread_pause) return -1;
            if (!bridge->thread_pause(bridge->thread_context, 1)) return 0;
            depth = pe_u32(section + 8);
            owner = pe_u32(section + 12);
        }
        if (depth == UINT32_MAX) return -1;
        ++depth;
    } else {
        if (!depth || owner != current)
            return -1;
        --depth;
    }
    r86_put_u32(section + 4, depth - 1);
    r86_put_u32(section + 8, depth);
    r86_put_u32(section + 12, depth ? current : 0);
    return 1;
}

/* Signed product fits in int64_t. Round the quotient to nearest, with
 * ties away from zero, before checking the signed result range. */
static uint32_t multiply_divide(const uint8_t *args)
{
    int64_t product = (int64_t)(int32_t)pe_u32(args) * (int32_t)pe_u32(args + 4);
    int64_t divisor = (int32_t)pe_u32(args + 8);
    if (!divisor) return UINT32_MAX;
    if (divisor < 0) { divisor = -divisor; product = -product; }
    int64_t half = divisor / 2;
    int64_t rounded = (product < 0 ? product - half : product + half) / divisor;
    return rounded < INT32_MIN || rounded > INT32_MAX ? UINT32_MAX : (uint32_t)rounded;
}

static uint32_t allocate_tls_slot(R86PlatformBridge *bridge)
{
    for (uint32_t slot = 0; slot < R86_TLS_SLOTS; ++slot) {
        if (bridge->process->tls_allocated[slot]) continue;
        bridge->process->tls_allocated[slot] = 1;
        return slot;
    }
    bridge->last_error = 259; /* ERROR_NO_MORE_ITEMS */
    return UINT32_MAX; /* TLS_OUT_OF_INDEXES */
}

static uint32_t tls_slot(R86PlatformBridge *bridge, unsigned op, const uint8_t *args)
{
    if (op == TLS_ALLOC) return allocate_tls_slot(bridge);
    R86Process *process = bridge->process;
    uint32_t *values = bridge->thread_tls ? bridge->thread_tls : process->tls_values;
    uint32_t slot = pe_u32(args);
    if (slot >= R86_TLS_SLOTS || !process->tls_allocated[slot]) {
        bridge->last_error = 87; /* ERROR_INVALID_PARAMETER */
        return 0;
    }
    if (op == TLS_GET) {
        bridge->last_error = 0; /* A zero value can also mean failure. */
        return values[slot];
    }
    if (op == TLS_SET) values[slot] = pe_u32(args + 4);
    else {
        process->tls_values[slot] = 0;
        if (bridge->thread_clear_tls) bridge->thread_clear_tls(bridge->thread_context, slot);
        process->tls_allocated[slot] = 0;
    }
    return 1;
}

static uint32_t heap_block(R86PlatformBridge *b, R86Heap *heap, unsigned op, const uint8_t *args)
{
    enum { NO_SERIALIZE = 1 };
    uint32_t flags = pe_u32(args + 4), operand = pe_u32(args + 8);
    if (op == HEAP_ALLOC && !(flags & ~(uint32_t)(NO_SERIALIZE | R86_HEAP_ZERO_MEMORY)))
        return r86_heap_alloc(b->process, heap, operand, flags);
    if (op == HEAP_REALLOC && !(flags & ~(uint32_t)(NO_SERIALIZE | R86_HEAP_ZERO_MEMORY | R86_HEAP_IN_PLACE_ONLY)))
        return r86_heap_realloc(b->process, heap, operand, pe_u32(args + 12), flags);
    if (op == HEAP_SIZE && !(flags & ~(uint32_t)NO_SERIALIZE))
        return r86_heap_size(b->process, heap, operand);
    if (op == HEAP_FREE) {
        if (!(flags & ~(uint32_t)NO_SERIALIZE) && r86_heap_free(b->process, heap, operand)) return 1;
        b->last_error = 87;
    }
    return op == HEAP_SIZE ? UINT32_MAX : 0;
}

static uint32_t heap_operation(R86PlatformBridge *b, unsigned op, const uint8_t *args)
{
    if (op == HEAP_PROCESS) return R86_DEFAULT_HEAP;
    uint32_t first = pe_u32(args);
    if (op == HEAP_CREATE) {
        /* Guest execution holds the process gate and heap storage is nonexecutable. */
        if (first & ~UINT32_C(1)) { b->last_error = 87; return 0; }
        uint32_t handle = r86_heap_create(b->process, pe_u32(args + 4), pe_u32(args + 8));
        if (!handle) b->last_error = 8;
        return handle;
    }
    R86Heap *heap = r86_process_heap(b->process, first);
    if (op == HEAP_DESTROY) {
        if (heap && r86_heap_destroy(b->process, heap)) return 1;
        b->last_error = 6;
        return 0;
    }
    if (heap) return heap_block(b, heap, op, args);
    if (op == HEAP_FREE) b->last_error = 6;
    return op == HEAP_SIZE ? UINT32_MAX : 0;
}

static size_t find_export(const char *name)
{
    size_t i = 0;
    while (i < sizeof exports / sizeof exports[0] && strcmp(name, exports[i].name))
        ++i;
    return i;
}

int r86_kernel_supported(const char *name)
{
    return find_export(name) < sizeof exports / sizeof exports[0];
}

int r86_kernel_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    size_t op = find_export(name);
    if (op == sizeof exports / sizeof exports[0])
        return 0;
    unsigned words = exports[op].words;
    const uint8_t *args = words ? r86_process_span(bridge->process, args_va, 4 * words, 0) : NULL;
    if (*argc < words || (words && !args))
        return fault(value, args_va);
    *argc = words;
    *value = 0;
    if (op == RAISE_EXCEPTION) return debugger_thread_name(bridge->process, args, value);
    if (op >= HEAP_PROCESS && op <= HEAP_SIZE) { *value = heap_operation(bridge, op, args); return 1; }
    if (op == MUL_DIV) { *value = multiply_divide(args); return 1; }
    if (op >= TLS_ALLOC && op <= TLS_SET) { *value = tls_slot(bridge, op, args); return 1; }
    if (op == ALLOCATE || op == RELEASE) {
        virtual_memory(bridge, op, args, value);
        return 1;
    }
    uint32_t address = pe_u32(args);
    if (op == SLIST_INIT) return initialize_slist(bridge->process, address, value);
    bool interlocked = op == INCREMENT || op == DECREMENT;
    uint8_t *data = r86_process_span(bridge->process, address, interlocked ? 4 : 24, 1);
    if (!data)
        return fault(value, address);
    if (interlocked) {
        uint32_t current = pe_u32(data);
        *value = op == INCREMENT ? current + 1 : current - 1;
        r86_put_u32(data, *value);
        return 1;
    }
    int result = critical_section(bridge, op, data);
    if (result < 0) return fault(value, address);
    if (op == INITIALIZE_SPIN || op == TRY_ENTER) *value = (uint32_t)result;
    return 1;
}
