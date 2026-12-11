#ifndef RIFT86_INTERNAL_H
#define RIFT86_INTERNAL_H

#include "rift86.h"
#include <stdbool.h>

#define R86_GUARD_CHECK UINT32_C(0xfffffffe)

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
    INVALID, NOP, MOV, MOVZX, MOVSX, LEA, PUSH, POP, PUSHF, POPF, LEAVE,
    ADD, OR, ADC, SBB, AND, SUB, XOR, CMP, TEST, INC, DEC, NEGATE, COMPLEMENT,
    SHIFT_LEFT, SHIFT_RIGHT, SHIFT_ARITH, IMUL, XCHG, XADD, CMPXCHG, SETCC, CMOV,
    BT, BTS, BTR, BTC, SHLD, SHRD, CPUID, STRING,
    ROL, ROR, RCL, RCR, BSF, BSR, BSWAP, SIGN_ACC, SIGN_PAIR,
    WIDE_MUL, WIDE_IMUL, WIDE_DIV, WIDE_IDIV,
    X87_WAIT, X87_LOAD_CONTROL, X87_STORE_CONTROL, X87_STORE_STATUS, X87_CLEAR, X87_INIT,
    X87_LOAD_REAL, X87_LOAD_INTEGER, X87_STORE_REAL, X87_POP_REAL,
    X87_NEGATE, X87_ABS, X87_ARITHMETIC, X87_EXCHANGE, X87_COMPARE, X87_STORE_INTEGER, X87_LOG2, X87_ROUND, X87_SQRT,
    CALL_DIRECT, CALL_INDIRECT, JMP_DIRECT, JMP_INDIRECT, CONDITIONAL, NEAR_RET
} Operation;

enum { X87_COMPARE_POP = 3, X87_COMPARE_QUIET = 4, X87_COMPARE_EFLAGS = 8 };

typedef enum { NO_OPERAND, REGISTER, MEMORY, IMMEDIATE } OperandKind;
enum { NO_REG = 8 };
typedef struct {
    OperandKind kind;
    uint8_t reg, index, scale, width;
    uint32_t value;
    bool fs;
} Operand;

typedef struct {
    uint32_t address;
    uint8_t bytes[15], length, condition;
    bool fs;
    uint8_t repeat;
    R86Status status;
    Operand dst, src;
    uint32_t extra; /* Third immediate in three-operand IMUL. */
    bool third; /* Immediate present for IMUL, or pop after x87 arithmetic or integer store. */
} Instruction;

typedef struct {
    uint32_t code_rva;
    uint32_t tib_va; /* Zero selects the adapter's isolated FS:[0] fallback. */
    uint32_t tib_size;
    uint32_t stack_min;
    R86ImportHandler handler;
    uint32_t guard_slot;
    int (*guard_import)(void *context, uint32_t target);
    void (*checkpoint)(void *context);
    void *context;
    bool protect_code;
    bool callee_cleanup;
    uint32_t *remaining_steps, *seh_chain;
    bool *exiting;
    uint32_t *exit_code;
    uint32_t *import_ecx;
    uint32_t **import_edx;
    R86X87 *x87;
} R86Binding;

static inline bool contains(GuestMemory memory, uint32_t address, size_t width)
{
    if (address < memory.base)
        return false;
    size_t offset = address - memory.base;
    return offset < memory.size && width <= memory.size - offset;
}

R86_LOCAL Operation r86_decode(GuestMemory code, Instruction *instruction);
typedef struct {
    GuestMemory ram, code;
    uint8_t *writable;
    uint32_t frame_start, caller_esp;
    R86Binding binding;
} Machine;

R86_LOCAL uint32_t r86_address(const R86Context *cpu, Operand op);
R86_LOCAL const uint8_t *r86_memory_input(const Machine *m, const R86Context *cpu, Operand op, uint32_t *fault);
R86_LOCAL uint8_t *r86_memory_output(const Machine *m, const R86Context *cpu, Operand op, uint32_t *fault);
R86_LOCAL bool r86_read(const Machine *m, const R86Context *cpu, Operand op,
                        uint32_t *value, uint32_t *fault);
R86_LOCAL bool r86_write(const Machine *m, R86Context *cpu, Operand op,
                         uint32_t value, uint32_t *fault);
R86_LOCAL bool r86_data_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                             Operation op, uint32_t *fault);
R86_LOCAL bool r86_string_step(const Machine *m, R86Context *cpu, const Instruction *ins, uint32_t *fault);
R86_LOCAL uint32_t r86_double_shift(Operation op, uint32_t dst, uint32_t src, uint32_t count, uint32_t *flags);
R86_LOCAL R86Status r86_wide(R86Context *cpu, Operation op, unsigned width, uint32_t operand);
R86_LOCAL R86Status r86_x87_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                               Operation op, uint32_t *fault);
R86_LOCAL uint32_t r86_rotate(Operation op, uint32_t x, uint32_t count, unsigned width, uint32_t *flags);
R86_LOCAL uint32_t r86_alu(Operation op, uint32_t left, uint32_t right, unsigned width,
                           uint32_t *flags);
R86_LOCAL bool r86_condition(uint32_t flags, uint8_t condition);

static inline Operand r86_mem(uint32_t address, unsigned width)
{
    return (Operand){MEMORY, NO_REG, NO_REG, 0, (uint8_t)width, address, false};
}
static inline uint32_t r86_sign_extend(uint32_t v, unsigned width)
{
    uint32_t sign = UINT32_C(1) << (width * 8 - 1);
    return (v ^ sign) - sign;
}

/* memory.code_size is the exclusive end RVA of the instruction window. */
R86_LOCAL R86Result r86_call_mapped_from(R86Cpu *cpu, R86Memory memory,
                                          const R86Call *call, R86Binding binding);

#endif
