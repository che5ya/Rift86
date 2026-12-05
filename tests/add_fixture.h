#ifndef RIFT86_ADD_FIXTURE_H
#define RIFT86_ADD_FIXTURE_H

/* mov eax,[esp+4]; add eax,[esp+8]; ret (Intel SDM Vol. 2). */
#define RIFT86_ADD_BYTES 0x8b,0x44,0x24,0x04, 0x03,0x44,0x24,0x08, 0xc3

#ifndef __ASSEMBLER__

#include "rift86.h"

enum { STACK = 32, MEMORY_SIZE = 64, RETURN_ADDRESS = 256 };
enum { CARRY = 1, PARITY = 4, AUX_CARRY = 16, ZERO = 64, SIGN = 128, OVERFLOW = 2048 };
enum { ADD_FLAGS = CARRY | PARITY | AUX_CARRY | ZERO | SIGN | OVERFLOW };

typedef struct {
    uint32_t left, right, expected_sum, expected_flags;
} AddCase;

static const AddCase add_cases[] = {
    {7, 35, 42, 0},
    {0xffffffff, 1, 0, CARRY | PARITY | AUX_CARRY | ZERO},
    {0x7fffffff, 1, 0x80000000, PARITY | AUX_CARRY | SIGN | OVERFLOW},
    {0x80000000, 0x80000000, 0, CARRY | PARITY | ZERO | OVERFLOW},
    {0xffffffff, 0, 0xffffffff, PARITY | SIGN},
    {15, 1, 16, AUX_CARRY},
};

static void store32(uint8_t *dst, uint32_t value)
{
    for (unsigned int i = 0; i < 4; i++)
        dst[i] = (uint8_t)(value >> (8 * i));
}

static R86Cpu prepare_add(uint8_t *memory, const AddCase *input)
{
    static const uint8_t function[] = {RIFT86_ADD_BYTES};
    for (size_t i = 0; i < sizeof function; i++)
        memory[i] = function[i];
    store32(memory + STACK, RETURN_ADDRESS);
    store32(memory + STACK + 4, input->left);
    store32(memory + STACK + 8, input->right);
    /* Seed all ADD flags so cases exercise clearing as well as setting them. */
    return (R86Cpu){.esp = STACK, .eflags = 0x202 | ADD_FLAGS};
}
#endif
#endif
