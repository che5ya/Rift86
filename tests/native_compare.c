#include "add_fixture.h"
#include "rift86_internal.h"

/* These words are written by native_call in this order. */
typedef struct {
    uint32_t eax, eflags, esp_delta, left_after, right_after;
} Observation;
extern void native_call(uint32_t left, uint32_t right, Observation *state);

/* Each observation below is written by the real stdcall or by the host
 * dispatcher. Native data labels sit just after the ELF text/rodata. */
typedef struct { uint32_t flags_in, flags_out, eax, esp_difference; } CallObservation;
extern void native_file_observe(CallObservation *state);
extern const uint8_t native_file_code[], native_file_end[];
extern uint32_t native_file_slot, native_file_word, native_file_args[2];

typedef struct {
    uint8_t bytes[65536];
    uint32_t base, arguments[2];
} FileCase;

static uint32_t read32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static int emulate_file_callee(void *context, uint32_t target, uint32_t args_va,
                               uint32_t *argc, uint32_t *value)
{
    FileCase *test = context;
    if (target != native_file_slot || *argc != 2 || args_va < test->base ||
        args_va - test->base > sizeof test->bytes - 8)
        return 0;
    const uint8_t *arguments = &test->bytes[args_va - test->base];
    test->arguments[0] = read32(arguments);
    test->arguments[1] = read32(arguments + 4);
    *value = 0x89abcdef;
    return 1;
}

static int compare_file_call(void)
{
    static FileCase test;
    CallObservation native;
    native_file_observe(&native);
    test.base = (uint32_t)(uintptr_t)native_file_code;
    size_t code_size = (uintptr_t)native_file_end - test.base;
    uint32_t slot = (uint32_t)(uintptr_t)&native_file_slot - test.base;
    uint32_t word = (uint32_t)(uintptr_t)&native_file_word - test.base;
    if (code_size > sizeof test.bytes || word > sizeof test.bytes - 32 || slot > sizeof test.bytes - 32)
        return 21;
    for (size_t i = 0; i < code_size; ++i)
        test.bytes[i] = native_file_code[i];
    store32(test.bytes + slot, native_file_slot);
    R86Memory memory = {test.bytes, sizeof test.bytes, test.base, code_size};
    uint32_t top = test.base + sizeof test.bytes;
    R86Cpu cpu = {.eip = test.base, .esp = top, .eflags = native.flags_in};
    R86Call call = {.return_address = UINT32_MAX, .step_limit = 12};
    R86Binding binding = {.handler = emulate_file_callee, .context = &test};
    R86Result r = r86_call_mapped_from(&cpu, memory, &call, binding);
    if (r.status != R86_RETURNED || cpu.eax != native.eax || read32(test.bytes + word) != native_file_word ||
        top - cpu.esp != native.esp_difference || ((cpu.eflags ^ native.flags_out) & ADD_FLAGS) ||
        test.arguments[0] != native_file_args[0] || test.arguments[1] != native_file_args[1])
        return 22;
    return 0;
}

extern void native_window_observe(uint32_t hwnd, uint32_t msg, uint32_t w, uint32_t l,
                                  CallObservation *state);
extern const uint8_t native_window_code[], native_window_end[];

static int compare_window_proc(void)
{
    size_t code_size = (uintptr_t)native_window_end - (uintptr_t)native_window_code;
    uint8_t ram[128] = {0};
    if (code_size > sizeof ram - 20)
        return 23;
    for (size_t i = 0; i < code_size; ++i)
        ram[i] = native_window_code[i];
    const uint32_t messages[] = {0x8001, 0x205, 0, 0x80000000};
    R86Memory memory = {ram, sizeof ram, 0, code_size};
    for (size_t i = 0; i < sizeof messages / sizeof messages[0]; ++i) {
        uint32_t args[4] = {5678, messages[i], 0xffffffff, 1};
        CallObservation native;
        native_window_observe(args[0], args[1], args[2], args[3], &native);
        R86Cpu cpu = {.esp = sizeof ram, .eflags = native.flags_in};
        R86Call call = {.args = args, .arg_count = 4, .return_address = UINT32_MAX, .step_limit = 10};
        R86Binding binding = {.callee_cleanup = true};
        R86Result result = r86_call_mapped_from(&cpu, memory, &call, binding);
        if (result.status != R86_RETURNED || cpu.eax != native.eax ||
            ((cpu.eflags ^ native.flags_out) & ADD_FLAGS) || sizeof ram - cpu.esp != native.esp_difference)
            return 24 + (int)i;
    }
    return 0;
}

int compare_native(void)
{
    for (size_t i = 0; i < sizeof add_cases / sizeof add_cases[0]; i++) {
        const AddCase *input = &add_cases[i];
        Observation native;
        native_call(input->left, input->right, &native);
        uint8_t memory[MEMORY_SIZE] = {0};
        R86Cpu cpu = prepare_add(memory, input);
        R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 3);
        if (r.status != R86_RETURNED || cpu.eip != RETURN_ADDRESS ||
            cpu.eax != native.eax || ((cpu.eflags ^ native.eflags) & ADD_FLAGS) ||
            cpu.esp - STACK != native.esp_delta || native.left_after != input->left ||
            native.right_after != input->right)
            return (int)i + 1; /* Failing vector number, starting at one. */
    }
    int status = compare_file_call();
    return status ? status : compare_window_proc();
}
