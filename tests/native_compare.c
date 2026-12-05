#include "add_fixture.h"

/* These words are written by native_call in this order. */
typedef struct {
    uint32_t eax, eflags, esp_delta, left_after, right_after;
} Observation;
extern void native_call(uint32_t left, uint32_t right, Observation *state);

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
    return 0;
}
