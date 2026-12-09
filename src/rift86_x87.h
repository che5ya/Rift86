#ifndef RIFT86_X87_INTERNAL_H
#define RIFT86_X87_INTERNAL_H
#include "rift86_internal.h"

enum { FP_INVALID = 0x01, FP_DENORMAL = 0x02, FP_ZERO_DIVIDE = 0x04, FP_OVERFLOW = 0x08,
       FP_UNDERFLOW = 0x10, FP_PRECISION = 0x20, EXT_BIAS = 16383, EXT_EXP = 0x7fff, EXT_SIGN = 0x8000 };
enum { RESET_CONTROL = 0x037f, CONTROL_BITS = 0x1f3f, CONTROL_BIT6 = 0x40,
       EXCEPTION_FLAGS = 0x003f, EXCEPTION_SUMMARY = 0x0080, BUSY = 0x8000,
       STACK_FAULT = 0x40, ROUND_UP = 0x0200, TOP_MASK = 0x3800, TOP_SHIFT = 11 };

#define INTEGER_BIT (UINT64_C(1) << 63)
#define QUIET_BIT (UINT64_C(1) << 62)

/* These operation numbers match the x87 memory-opcode extension. */
typedef enum { FP_ADD, FP_MUL, FP_SUB = 4, FP_RSUB, FP_DIV, FP_RDIV } X87Operation;

typedef struct {
    R86X87Value value;
    unsigned flags;
    bool rounded_up, suppress;
} X87Arithmetic;

typedef struct { uint64_t bits; unsigned flags; bool rounded_up; } X87Rounded;
typedef struct { R86X87Value value; unsigned flags; } X87Load;

static inline R86X87 *x87_for_step(const Machine *m, R86Context *cpu)
{
    return m->binding.x87 ? m->binding.x87 : &cpu->x87;
}

static inline uint16_t control(const R86X87 *x87)
{
    return x87->control ? x87->control : RESET_CONTROL;
}

static inline unsigned top(const R86X87 *x87)
{
    return (x87->status & TOP_MASK) >> TOP_SHIFT;
}

static inline void set_top(R86X87 *x87, unsigned slot)
{
    x87->status = (uint16_t)((x87->status & ~TOP_MASK) | (slot << TOP_SHIFT));
}

static inline void pop_stack(R86X87 *x87, unsigned slot)
{
    x87->occupied &= (uint8_t)~(1u << slot);
    set_top(x87, (slot + 1) & 7);
}

static inline unsigned raise_flags(R86X87 *x87, unsigned flags)
{
    unsigned unmasked = flags & EXCEPTION_FLAGS & ~control(x87);
    x87->status |= (uint16_t)flags;
    if (unmasked) x87->status |= EXCEPTION_SUMMARY | BUSY;
    return unmasked;
}

R86_LOCAL extern const R86X87Value r86_x87_indefinite;
R86_LOCAL X87Rounded r86_x87_round(uint64_t sig, unsigned shift, unsigned mode, bool negative);
R86_LOCAL bool r86_x87_read_real(const Machine *m, const R86Context *cpu, Operand source,
                                X87Load *input, uint32_t *fault);
R86_LOCAL R86Status r86_x87_stack_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                                      Operation op, uint32_t *fault);
R86_LOCAL X87Arithmetic r86_x87_log2(R86X87Value x, R86X87Value y, uint16_t cw);
R86_LOCAL X87Arithmetic r86_x87_integral(R86X87Value value, uint16_t cw);
R86_LOCAL X87Arithmetic r86_x87_sqrt(R86X87Value value, uint16_t cw);
R86_LOCAL X87Arithmetic r86_x87_arithmetic(R86X87Value left, R86X87Value right,
                                            uint16_t control, X87Operation op, unsigned flags);
#endif
