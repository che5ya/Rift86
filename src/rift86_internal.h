#ifndef RIFT86_INTERNAL_H
#define RIFT86_INTERNAL_H

#include "rift86.h"
#include <stdbool.h>

#if defined(__GNUC__) && !defined(_WIN32)
#define R86_LOCAL __attribute__((visibility("hidden")))
#else
#define R86_LOCAL
#endif

typedef struct {
    const uint8_t *bytes;
    size_t size;
    uint32_t base;
} GuestMemory;

typedef enum {
    INVALID, MOV_STACK, ADD_STACK, MOV_IMMEDIATE, NEAR_RET, PUSH_EAX,
    PUSH_IMMEDIATE, LOAD_ABSOLUTE, LOAD_INDIRECT, STORE_ABSOLUTE, IMPORT_CALL,
    CMP_IMMEDIATE, SHORT_BRANCH
} Operation;

typedef struct {
    uint32_t address;
    uint8_t bytes[6]; /* FF 15 disp32 is the longest supported encoding. */
    uint8_t length;
    R86Status status;
} Instruction;

typedef struct {
    uint32_t code_rva;
    uint32_t stack_min;
    R86ImportHandler handler;
    void *context;
    bool protect_code;
    bool callee_cleanup;
    uint32_t *remaining_steps;
} R86Binding;

static inline bool contains(GuestMemory memory, uint32_t address, size_t width)
{
    if (address < memory.base)
        return false;
    size_t offset = address - memory.base;
    return offset < memory.size && width <= memory.size - offset;
}

R86_LOCAL Operation r86_decode(GuestMemory code, Instruction *instruction);
R86_LOCAL void r86_add_eax(R86Cpu *cpu, uint32_t operand);
R86_LOCAL void r86_compare_eax(R86Cpu *cpu, uint32_t operand);

/* memory.code_size is the exclusive end RVA of the instruction window. */
R86_LOCAL R86Result r86_call_mapped_from(R86Cpu *cpu, R86Memory memory,
                                          const R86Call *call, R86Binding binding);

#endif
