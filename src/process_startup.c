/* Win86emu's kernel32_stub specifies stdcall/1 for both GetStartupInfo
 * forms, stdcall/2 for InterlockedExchange and stdcall/3 for CompareExchange. */
#include "process_startup.h"
#include "pe_bytes.h"
#include "platform_handles.h"
#include "platform_host.h"

#include <stdatomic.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

typedef enum { UNKNOWN, STARTUP_INFO, EXCHANGE, COMPARE_EXCHANGE,
               UNHANDLED_FILTER, GET_ERROR_MODE, SET_ERROR_MODE } Operation;
static Operation operation(const char *name)
{
    if (!strcmp(name, "GetStartupInfoA") || !strcmp(name, "GetStartupInfoW")) return STARTUP_INFO;
    if (!strcmp(name, "InterlockedExchange")) return EXCHANGE;
    if (!strcmp(name, "InterlockedCompareExchange")) return COMPARE_EXCHANGE;
    if (!strcmp(name, "SetUnhandledExceptionFilter")) return UNHANDLED_FILTER;
    if (!strcmp(name, "GetErrorMode")) return GET_ERROR_MODE;
    if (!strcmp(name, "SetErrorMode")) return SET_ERROR_MODE;
    return UNKNOWN;
}

int r86_startup_supported(const char *name)
{
    return operation(name) != UNKNOWN;
}

static void startup_info(uint8_t *out)
{
    /* Both x86 layouts are 68 bytes. Our guest is launched in the current
     * desktop, with no explicit title and no inherited CRT descriptor blob. */
    memset(out, 0, 68);
    r86_put_u32(out, 68);
    uint32_t flags = 0x100; /* Our runner passes its three streams to the guest. */
#ifdef _WIN32
    STARTUPINFOW s = {.cb = sizeof s};
    GetStartupInfoW(&s);
    r86_put_u32(out + 16, s.dwX);
    r86_put_u32(out + 20, s.dwY);
    r86_put_u32(out + 24, s.dwXSize);
    r86_put_u32(out + 28, s.dwYSize);
    r86_put_u32(out + 32, s.dwXCountChars);
    r86_put_u32(out + 36, s.dwYCountChars);
    r86_put_u32(out + 40, s.dwFillAttribute);
    flags |= s.dwFlags & 0xff; /* Scalar position, size, colors and show flags. */
    out[48] = (uint8_t)s.wShowWindow;
    out[49] = (uint8_t)(s.wShowWindow >> 8);
#endif
    r86_put_u32(out + 44, flags);
    for (unsigned i = 0; i < 3; ++i) {
        uintptr_t native;
        if (!r86_platform_std(i, &native))
            r86_put_u32(out + 56 + 4 * i, R86_STDIN_HANDLE + i);
    }
}

static atomic_flag startup_lock = ATOMIC_FLAG_INIT;

static void acquire(void)
{
    while (atomic_flag_test_and_set_explicit(&startup_lock, memory_order_seq_cst)) {}
}

static void release(void)
{
    atomic_flag_clear_explicit(&startup_lock, memory_order_seq_cst);
}

/* Guest RAM can be unaligned on the host. Serialize the little-endian
 * read/modify/write without casting that storage to an atomic. */
static uint32_t exchange(uint8_t *dest, uint32_t desired, uint32_t compare, Operation op)
{
    acquire();
    uint32_t previous = pe_u32(dest);
    if (op == EXCHANGE || previous == compare)
        r86_put_u32(dest, desired);
    release();
    return previous;
}

static int set_filter(R86Process *process, uint32_t va, uint32_t *value)
{
    const R86PeImage *image = process->image;
    uint32_t code = image->base + image->code_rva;
    if (va && (va < code || va - code >= image->code_size)) {
        *value = va;
        return -1;
    }
    /* Record the guest VA; CPU exceptions still produce interpreter diagnostics. */
    acquire();
    *value = process->unhandled_filter;
    process->unhandled_filter = va;
    release();
    return 1;
}

static uint32_t error_mode(R86Process *process, Operation op, uint32_t mode)
{
    acquire();
#ifdef _WIN32
    /* The guest starts with its launching process's error mode. */
    if (!process->error_mode_initialized) {
        process->error_mode = GetErrorMode();
        process->error_mode_initialized = 1;
    }
#endif
    uint32_t previous = process->error_mode;
    if (op == SET_ERROR_MODE)
        process->error_mode = mode | (previous & 4); /* SEM_NOALIGNMENTFAULTEXCEPT is sticky. */
    release();
    return previous;
}

int r86_startup_dispatch(R86PlatformBridge *b, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value)
{
    Operation op = operation(name);
    if (op == UNKNOWN) return 0;
    if (op == GET_ERROR_MODE) {
        *argc = 0;
        *value = error_mode(b->process, op, 0);
        return 1;
    }
    uint32_t n = op == COMPARE_EXCHANGE ? 3 : op == EXCHANGE ? 2 : 1;
    const uint8_t *args = r86_process_span(b->process, args_va, n * 4, 0);
    *value = args_va;
    if (!args || *argc < n) return -1;
    *argc = n;
    uint32_t va = pe_u32(args);
    if (op == UNHANDLED_FILTER) return set_filter(b->process, va, value);
    if (op == SET_ERROR_MODE) {
        *value = error_mode(b->process, op, va);
        return 1;
    }
    uint8_t *out = r86_process_span(b->process, va, op == STARTUP_INFO ? 68 : 4, 1);
    if (!out || (op != STARTUP_INFO && (va & 3))) {
        *value = va;
        return -1;
    }
    if (op == STARTUP_INFO) {
        startup_info(out);
        *value = 0; /* Void return. */
    } else {
        uint32_t compare = op == COMPARE_EXCHANGE ? pe_u32(args + 8) : 0;
        *value = exchange(out, pe_u32(args + 4), compare, op);
    }
    return 1;
}
