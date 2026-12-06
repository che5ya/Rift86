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
    uint32_t import_ecx;
    uint32_t steps_left, step_limit;
    unsigned callback_depth;
    bool running, exiting;
    uint32_t exit_code, seh_chain;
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
                           size_t stack_rva, R86CodeRange code)
{
    if (thread.running || !bytes || !stack_rva || stack_rva > size || size > UINT32_MAX - base)
        return 0;
    if (code.size == 0 || code.rva >= stack_rva || code.size > stack_rva - code.rva)
        return 0;

    uint32_t top = (base + (uint32_t)size) & ~UINT32_C(3);
    uint32_t stack_min = base + (uint32_t)stack_rva;
    if (top < stack_min || top - stack_min < (1 + R86_MAX_ARGS) * sizeof(DWORD))
        return 0;

    thread = (Win86Thread){
        .ram = {.bytes = bytes, .size = size, .base = base, .code_size = code.rva + code.size},
        .binding = {.code_rva = code.rva, .stack_min = stack_min, .protect_code = true},
        .stack_top = top, .seh_chain = UINT32_MAX, .step_limit = 65536,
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

int r86_win86_set_tib(uint32_t guest_va)
{
    if (thread.running || !thread.ram.bytes || !guest_va || (guest_va & 3) ||
        guest_va < thread.ram.base || guest_va > thread.binding.stack_min ||
        R86_NT_TIB_SIZE > thread.binding.stack_min - guest_va)
        return 0;
    uint32_t rva = guest_va - thread.ram.base;
    if (rva < thread.ram.code_size && rva + R86_NT_TIB_SIZE > thread.binding.code_rva)
        return 0;

    /* winnt.h NT_TIB32 layout, including three unused pointer-sized fields. */
    uint32_t words[] = {UINT32_MAX, thread.stack_top, thread.binding.stack_min, 0, 0, 0, guest_va};
    uint8_t *tib = thread.ram.bytes + rva;
    for (unsigned i = 0; i < sizeof words / sizeof words[0]; ++i)
        for (unsigned j = 0; j < 4; ++j)
            tib[4 * i + j] = (uint8_t)(words[i] >> (8 * j));
    thread.binding.tib_va = guest_va;
    return 1;
}

void r86_win86_set_step_limit(uint32_t limit)
{
    if (!thread.running)
        thread.step_limit = limit;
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
    binding.seh_chain = &thread.seh_chain;
    binding.exiting = &thread.exiting;
    binding.exit_code = &thread.exit_code;
    binding.import_ecx = &thread.import_ecx;
    R86Call call = {.args = args, .arg_count = count,
                    .return_address = UINT32_MAX, .step_limit = thread.step_limit};
    out->result = r86_call_mapped_from(&out->cpu, thread.ram, &call, binding);
}

static R86Win86Outcome callback(uint32_t proc, const uint32_t *args, size_t count, bool stdcall)
{
    uint32_t top = thread.callback_top;
    R86Win86Outcome out = initial(proc, top);
    if (!thread.running || !top || (stdcall && !args))
        return out;
    if (thread.callback_depth >= 8) {
        out.result.status = R86_CALLBACK_LIMIT;
        return out;
    }
    thread.callback_depth++;
    thread.callback_top = 0;
    run(&out, args, count, stdcall);
    thread.callback_top = top;
    thread.callback_depth--;
    return out;
}

int r86_win86_callback_ready(void)
{
    return thread.running && thread.callback_top && !thread.exiting && thread.callback_depth < 8;
}

uint32_t r86_win86_import_ecx(void)
{
    return thread.callback_top ? thread.import_ecx : 0;
}

R86Win86Outcome r86_win86_callback(uint32_t proc, const uint32_t args[4])
{
    return callback(proc, args, 4, true);
}

R86Win86Outcome r86_win86_cdecl_callback(uint32_t proc)
{
    return callback(proc, NULL, 0, false);
}

R86Win86Outcome r86_win86_cdecl_callback_args(uint32_t proc, const uint32_t *args, size_t count)
{
    if (count > R86_MAX_ARGS || (count && !args))
        return initial(proc, thread.callback_top);
    return callback(proc, args, count, false);
}

R86Win86Outcome r86_win86_stdcall_callback(uint32_t proc, uint32_t arg)
{
    return callback(proc, &arg, 1, true);
}

void r86_win86_exit(uint32_t value)
{
    if (thread.running) {
        thread.exiting = true;
        thread.exit_code = value;
    }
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
    thread.exiting = false;
    thread.steps_left = thread.step_limit;
    run(&outcome, args, (size_t)NParams, false);
    thread.running = false;
    thread.last = outcome;
    return (outcome.result.status == R86_RETURNED || outcome.result.status == R86_PROCESS_EXIT)
           ? outcome.cpu.eax : 0;
}
