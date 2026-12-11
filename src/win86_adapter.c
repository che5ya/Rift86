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
    R86X87 x87;
    R86ImportHandler imports;
    uint32_t callback_top;
    uint32_t import_ecx;
    uint32_t *import_edx;
    uint32_t steps_left, step_limit;
    unsigned callback_depth;
    bool running, exiting;
    uint32_t exit_code, seh_chain;
} Win86Thread;

/* The loader binds its buffer and x87 state on each calling thread.
 * Each EmuExecute invocation has its own integer registers.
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

static int dispatch(void *context, uint32_t target, uint32_t args_va, uint32_t *argc, uint32_t *value)
{
    /* import_step has already pushed the guest CALL return VA just below the
     * argument block; callbacks grow down from that saved slot. */
    uint32_t previous = thread.callback_top;
    thread.callback_top = args_va - 4;
    int handled = thread.imports(context, target, args_va, argc, value);
    thread.callback_top = previous;
    return handled;
}

static int thread_data_range(uint32_t guest_va, uint32_t size)
{
    if (thread.running || !thread.ram.bytes || !guest_va || (guest_va & 3) ||
        !contains((GuestMemory){thread.ram.bytes, thread.ram.size, thread.ram.base}, guest_va, size) ||
        (guest_va < thread.stack_top && guest_va + size > thread.binding.stack_min))
        return 0;
    uint32_t rva = guest_va - thread.ram.base;
    return rva >= thread.ram.code_size || rva + size <= thread.binding.code_rva;
}

int r86_win86_set_stack(uint32_t low, uint32_t high)
{
    if (thread.running || !thread.ram.bytes || ((low | high) & 3) || low > high ||
        high - low < (1 + R86_MAX_ARGS) * sizeof(DWORD) ||
        high > thread.ram.base + thread.ram.size || low < thread.ram.base + thread.ram.code_size)
        return 0;
    thread.binding.stack_min = low;
    thread.stack_top = high;
    return 1;
}

static int set_thread_block(uint32_t guest_va, uint32_t size, uint32_t tls_vector)
{
    if (!thread_data_range(guest_va, size)) return 0;
    /* winnt.h NT_TIB32 followed by fields up to the x86 static TLS vector. */
    uint32_t words[R86_TEB_TLS_SIZE / 4] = {
        UINT32_MAX, thread.stack_top, thread.binding.stack_min, 0, 0, 0, guest_va,
        [R86_TEB_TLS_OFFSET / 4] = tls_vector
    };
    uint8_t *data = thread.ram.bytes + (guest_va - thread.ram.base);
    for (uint32_t i = 0; i < size / 4; ++i)
        for (unsigned j = 0; j < 4; ++j)
            data[4 * i + j] = (uint8_t)(words[i] >> (8 * j));
    thread.binding.tib_va = guest_va;
    thread.binding.tib_size = size;
    return 1;
}

int r86_win86_set_tib(uint32_t guest_va)
{
    return set_thread_block(guest_va, R86_NT_TIB_SIZE, 0);
}

int r86_win86_set_teb_tls(uint32_t guest_va, uint32_t tls_vector)
{
    return thread_data_range(tls_vector, 4) &&
           set_thread_block(guest_va, R86_TEB_TLS_SIZE, tls_vector);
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
    thread.binding.context = context;
    thread.binding.handler = handler ? dispatch : NULL;
}

void r86_win86_set_checkpoint(void (*checkpoint)(void *))
{
    if (!thread.running) thread.binding.checkpoint = checkpoint;
}

int r86_win86_set_guard(uint32_t slot, int (*allows_import)(void *, uint32_t))
{
    if (!allows_import || !thread_data_range(slot, 4)) return 0;
    uint8_t *pointer = thread.ram.bytes + (slot - thread.ram.base);
    for (unsigned i = 0; i < 4; ++i)
        pointer[i] = (uint8_t)(R86_GUARD_CHECK >> (8 * i));
    thread.binding.guard_slot = slot;
    thread.binding.guard_import = allows_import;
    return 1;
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
    binding.import_edx = &thread.import_edx;
    binding.x87 = &thread.x87;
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

void r86_win86_set_import_edx(uint32_t value)
{
    if (thread.callback_top && thread.import_edx) *thread.import_edx = value;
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

static R86Win86Outcome execute(uint32_t proc, const uint32_t *args, size_t count, bool stdcall)
{
    R86Win86Outcome outcome = initial(proc, thread.stack_top);
    if (thread.running) return outcome;
    if (thread.ram.bytes) {
        thread.running = true;
        thread.exiting = false;
        thread.steps_left = thread.step_limit;
        run(&outcome, args, count, stdcall);
        thread.running = false;
    }
    thread.last = outcome;
    return outcome;
}

R86Win86Outcome r86_win86_tls_attach(uint32_t proc, uint32_t module)
{
    return r86_win86_tls_notify(proc, module, 1);
}

R86Win86Outcome r86_win86_tls_notify(uint32_t proc, uint32_t module, uint32_t reason)
{
    const uint32_t args[] = {module, reason, 0};
    return execute(proc, args, sizeof args / sizeof args[0], true);
}

R86Win86Outcome r86_win86_thread_start(uint32_t proc, uint32_t arg)
{
    return execute(proc, &arg, 1, true);
}

DWORD R86_CDECL EmuExecute(DWORD Addr, int NParams, ...)
{
    if (thread.running)
        return 0;
    if (!thread.ram.bytes || NParams < 0 || NParams > R86_MAX_ARGS) {
        thread.last = initial(Addr, thread.stack_top);
        return 0;
    }
    uint32_t args[R86_MAX_ARGS];
    va_list ap;
    va_start(ap, NParams);
    for (int i = 0; i < NParams; ++i)
        args[i] = va_arg(ap, DWORD);
    va_end(ap);

    R86Win86Outcome outcome = execute(Addr, args, (size_t)NParams, false);
    return (outcome.result.status == R86_RETURNED || outcome.result.status == R86_PROCESS_EXIT)
           ? outcome.cpu.eax : 0;
}
