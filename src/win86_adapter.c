#include "win86_adapter.h"
#include "rift86_internal.h"

#include <stdarg.h>

#ifdef _MSC_VER
#define R86_THREAD_LOCAL __declspec(thread)
#else
#define R86_THREAD_LOCAL _Thread_local
#endif

typedef struct {
    R86Memory ram;
    R86Binding binding;
    uint32_t stack_top;
    R86Win86Outcome last;
} Win86Thread;

/* The loader binds its buffer on each calling thread. All guest CPU state is
 * local to one EmuExecute invocation; no legacy engine instances are loaded.
 */
static R86_THREAD_LOCAL Win86Thread thread = {
    .last.result.status = R86_INVALID_ARGUMENT
};

BOOL R86_CDECL EmuInitialize(void)
{
    /* Win86emu initializes before loading the guest image. */
    return 1;
}

int r86_win86_bind_section(uint32_t base, uint8_t *bytes, size_t size,
                           size_t image_size, R86CodeRange code)
{
    if (!bytes || !image_size || image_size > size || size > UINT32_MAX - base)
        return 0;
    if (code.size == 0 || code.rva >= image_size || code.size > image_size - code.rva)
        return 0;

    uint32_t top = (base + (uint32_t)size) & ~UINT32_C(3);
    uint32_t image_end = base + (uint32_t)image_size;
    if (top < image_end || top - image_end < (1 + R86_MAX_ARGS) * sizeof(DWORD))
        return 0;

    thread = (Win86Thread){
        .ram = {.bytes = bytes, .size = size, .base = base, .code_size = code.rva + code.size},
        .binding = {.code_rva = code.rva, .stack_min = image_end, .protect_code = true},
        .stack_top = top,
        .last.result.status = R86_INVALID_ARGUMENT
    };
    return 1;
}

int r86_win86_bind(uint32_t base, uint8_t *bytes, size_t size, size_t image_size)
{
    return r86_win86_bind_section(base, bytes, size, image_size,
                                  (R86CodeRange){0, (uint32_t)image_size});
}

void r86_win86_set_imports(R86ImportHandler handler, void *context)
{
    thread.binding.handler = handler;
    thread.binding.context = context;
}

void r86_win86_unbind(void)
{
    thread = (Win86Thread){.last.result.status = R86_INVALID_ARGUMENT};
}

R86Win86Outcome r86_win86_last(void)
{
    return thread.last;
}

DWORD R86_CDECL EmuExecute(DWORD Addr, int NParams, ...)
{
    R86Win86Outcome outcome = {
        .cpu = {.eip = Addr, .esp = thread.stack_top, .eflags = 2},
        .result = {.status = R86_INVALID_ARGUMENT, .instruction_address = Addr}
    };
    if (!thread.ram.bytes || NParams < 0 || NParams > R86_MAX_ARGS) {
        thread.last = outcome;
        return 0;
    }
    if (Addr < thread.ram.base + thread.binding.code_rva ||
        Addr - thread.ram.base >= thread.ram.code_size) {
        outcome.result.status = R86_MEMORY_FAULT;
        outcome.result.access_address = Addr;
        thread.last = outcome;
        return 0;
    }

    uint32_t args[R86_MAX_ARGS];
    va_list ap;
    va_start(ap, NParams);
    for (int i = 0; i < NParams; ++i)
        args[i] = va_arg(ap, DWORD);
    va_end(ap);

    /* UINT32_MAX is outside every valid binding. Only RET to that sentinel
     * finishes a call. Bound execution even when the guest doesn't return. */
    R86Call call = {.args = args, .arg_count = (size_t)NParams,
                    .return_address = UINT32_MAX, .step_limit = 65536};
    outcome.result = r86_call_mapped_from(&outcome.cpu, thread.ram, &call, thread.binding);
    thread.last = outcome;
    return outcome.result.status == R86_RETURNED ? outcome.cpu.eax : 0;
}
