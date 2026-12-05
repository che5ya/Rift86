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
    R86ImportHandler imports;
    void *import_context;
    uint32_t callback_top;
    uint32_t steps_left;
    unsigned callback_depth;
    bool running;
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
    if (thread.running || !bytes || !image_size || image_size > size || size > UINT32_MAX - base)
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

static int dispatch(void *unused, uint32_t target, uint32_t args_va, uint32_t *argc, uint32_t *value)
{
    (void)unused;
    /* import_step has already pushed the guest CALL return VA just below the
     * argument block; callbacks grow down from that saved slot. */
    uint32_t previous = thread.callback_top;
    thread.callback_top = args_va - 4;
    int handled = thread.imports(thread.import_context, target, args_va, argc, value);
    thread.callback_top = previous;
    return handled;
}

void r86_win86_set_imports(R86ImportHandler handler, void *context)
{
    if (thread.running)
        return;
    thread.imports = handler;
    thread.import_context = context;
    thread.binding.handler = handler ? dispatch : NULL;
}

void r86_win86_unbind(void)
{
    if (!thread.running)
        thread = (Win86Thread){.last.result.status = R86_INVALID_ARGUMENT};
}

R86Win86Outcome r86_win86_last(void)
{
    return thread.last;
}

static R86Win86Outcome initial(uint32_t entry, uint32_t top)
{
    return (R86Win86Outcome){
        .cpu = {.eip = entry, .esp = top, .eflags = 2},
        .result = {.status = R86_INVALID_ARGUMENT, .instruction_address = entry}
    };
}

static void run(R86Win86Outcome *out, const uint32_t *args, size_t count, bool stdcall)
{
    uint32_t entry = out->cpu.eip;
    if (entry < thread.ram.base + thread.binding.code_rva ||
        entry - thread.ram.base >= thread.ram.code_size) {
        out->result.status = R86_MEMORY_FAULT;
        out->result.access_address = entry;
        return;
    }
    R86Binding binding = thread.binding;
    binding.callee_cleanup = stdcall;
    binding.remaining_steps = &thread.steps_left;
    R86Call call = {.args = args, .arg_count = count,
                    .return_address = UINT32_MAX, .step_limit = 65536};
    out->result = r86_call_mapped_from(&out->cpu, thread.ram, &call, binding);
}

R86Win86Outcome r86_win86_callback(uint32_t proc, const uint32_t args[4])
{
    uint32_t top = thread.callback_top;
    R86Win86Outcome out = initial(proc, top);
    if (!thread.running || !top || !args)
        return out;
    if (thread.callback_depth >= 8) {
        out.result.status = R86_CALLBACK_LIMIT;
        return out;
    }
    thread.callback_depth++;
    thread.callback_top = 0;
    run(&out, args, 4, true);
    thread.callback_top = top;
    thread.callback_depth--;
    return out;
}

DWORD R86_CDECL EmuExecute(DWORD Addr, int NParams, ...)
{
    if (thread.running)
        return 0;
    R86Win86Outcome outcome = initial(Addr, thread.stack_top);
    if (!thread.ram.bytes || NParams < 0 || NParams > R86_MAX_ARGS) {
        thread.last = outcome;
        return 0;
    }
    uint32_t args[R86_MAX_ARGS];
    va_list ap;
    va_start(ap, NParams);
    for (int i = 0; i < NParams; ++i)
        args[i] = va_arg(ap, DWORD);
    va_end(ap);

    thread.running = true;
    thread.steps_left = 65536;
    run(&outcome, args, (size_t)NParams, false);
    thread.running = false;
    thread.last = outcome;
    return outcome.result.status == R86_RETURNED ? outcome.cpu.eax : 0;
}
