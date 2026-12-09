/* Intel SDM Vol. 2, x87 arithmetic, FXCH, FCOM/FUCOM, and FIST/FISTP. */
#include "rift86_x87.h"

static R86Status sign_operation(R86X87 *x87, bool negate)
{
    unsigned slot = top(x87);
    x87->status &= ~ROUND_UP;
    if (!(x87->occupied & (1u << slot))) {
        if (raise_flags(x87, FP_INVALID | STACK_FAULT)) return R86_RETURNED;
        x87->reg[slot] = r86_x87_indefinite;
        x87->occupied |= (uint8_t)(1u << slot);
    } else if (negate) x87->reg[slot].sign_exponent ^= EXT_SIGN;
    else x87->reg[slot].sign_exponent &= EXT_EXP;
    return R86_RETURNED;
}

static R86Status finish_arithmetic(R86X87 *x87, unsigned dest, X87Arithmetic result, bool pop)
{
    x87->status &= ~ROUND_UP;
    unsigned unmasked = raise_flags(x87, result.flags);
    if (result.suppress || (unmasked & (FP_INVALID | FP_DENORMAL | FP_ZERO_DIVIDE))) return R86_RETURNED;
    if (result.rounded_up) x87->status |= ROUND_UP;
    x87->reg[dest] = result.value;
    x87->occupied |= (uint8_t)(1u << dest);
    if (pop) pop_stack(x87, top(x87));
    return R86_RETURNED;
}

static R86Status arithmetic(const Machine *m, const R86Context *cpu, R86X87 *x87,
                            const Instruction *ins, uint32_t *fault)
{
    unsigned flags = 0, slot = top(x87), dest = (slot + ins->dst.reg) & 7;
    unsigned need = 1u << dest;
    R86X87Value right;
    if (ins->src.kind == MEMORY) {
        X87Load input;
        if (!r86_x87_read_real(m, cpu, ins->src, &input, fault)) return R86_MEMORY_FAULT;
        flags = input.flags;
        right = input.value;
        if (flags & FP_INVALID) right.significand &= ~QUIET_BIT;
    } else {
        unsigned index = (slot + ins->src.reg) & 7;
        right = x87->reg[index];
        need |= 1u << index;
    }
    X87Arithmetic result = (x87->occupied & need) != need
        ? (X87Arithmetic){.value = r86_x87_indefinite, .flags = FP_INVALID | STACK_FAULT}
        : r86_x87_arithmetic(x87->reg[dest], right, control(x87), (X87Operation)ins->condition, flags);
    return finish_arithmetic(x87, dest, result, ins->third);
}

static R86Status logarithm(R86X87 *x87)
{
    unsigned slot = top(x87), dest = (slot + 1) & 7;
    unsigned needed = (1u << slot) | (1u << dest);
    X87Arithmetic result = (x87->occupied & needed) != needed
        ? (X87Arithmetic){.value = r86_x87_indefinite, .flags = FP_INVALID | STACK_FAULT}
        : r86_x87_log2(x87->reg[slot], x87->reg[dest], control(x87));
    return finish_arithmetic(x87, dest, result, true);
}

static R86Status unary_math(R86X87 *x87, Operation op)
{
    unsigned slot = top(x87);
    X87Arithmetic result = {.value = r86_x87_indefinite, .flags = FP_INVALID | STACK_FAULT};
    if (x87->occupied & (1u << slot)) {
        R86X87Value value = x87->reg[slot];
        uint16_t cw = control(x87);
        result = op == X87_SQRT ? r86_x87_sqrt(value, cw) : r86_x87_integral(value, cw);
    }
    return finish_arithmetic(x87, slot, result, false);
}

static R86Status exchange(R86X87 *x87, unsigned reg)
{
    unsigned slot = top(x87), other = (slot + reg) & 7;
    unsigned needed = (1u << slot) | (1u << other);
    x87->status &= ~ROUND_UP;
    if ((x87->occupied & needed) != needed) {
        if (raise_flags(x87, FP_INVALID | STACK_FAULT)) return R86_RETURNED;
        if (!(x87->occupied & (1u << slot))) x87->reg[slot] = r86_x87_indefinite;
        if (!(x87->occupied & (1u << other))) x87->reg[other] = r86_x87_indefinite;
        x87->occupied |= (uint8_t)needed;
    }
    R86X87Value old = x87->reg[slot];
    x87->reg[slot] = x87->reg[other];
    x87->reg[other] = old;
    return R86_RETURNED;
}

typedef enum { GREATER, LESS, EQUAL, UNORDERED } Relation;

static bool is_nan(R86X87Value value)
{
    return (value.sign_exponent & EXT_EXP) == EXT_EXP && (value.significand & ~INTEGER_BIT);
}

static bool is_denormal(R86X87Value value)
{
    return !(value.sign_exponent & EXT_EXP) && value.significand;
}

static Relation compare_value(R86X87Value left, R86X87Value right, unsigned *flags, bool quiet)
{
    bool left_nan = is_nan(left), right_nan = is_nan(right);
    if (left_nan || right_nan) {
        if (!quiet || (left_nan && !(left.significand & QUIET_BIT)) ||
            (right_nan && !(right.significand & QUIET_BIT))) *flags = FP_INVALID;
        return UNORDERED;
    }
    if (is_denormal(left) || is_denormal(right)) *flags |= FP_DENORMAL;
    unsigned left_exp = left.sign_exponent & EXT_EXP, right_exp = right.sign_exponent & EXT_EXP;
    bool left_negative = (left.sign_exponent & EXT_SIGN) && left.significand;
    bool right_negative = (right.sign_exponent & EXT_SIGN) && right.significand;
    if (left_negative != right_negative) return left_negative ? LESS : GREATER;
    if (left_exp == right_exp && left.significand == right.significand) return EQUAL;
    bool smaller = left_exp == right_exp ? left.significand < right.significand : left_exp < right_exp;
    return smaller != left_negative ? LESS : GREATER;
}

static R86Status compare(const Machine *m, R86Context *cpu, R86X87 *x87,
                         const Instruction *ins, uint32_t *fault)
{
    Operand source = ins->src;
    unsigned slot = top(x87), needed = 1u << slot;
    X87Load right = {0};
    if (source.kind == MEMORY) {
        if (!r86_x87_read_real(m, cpu, source, &right, fault)) return R86_MEMORY_FAULT;
    } else if (source.kind == REGISTER) {
        unsigned index = (slot + source.reg) & 7;
        right.value = x87->reg[index];
        needed |= 1u << index;
    }
    unsigned flags = right.flags;
    Relation relation = UNORDERED;
    if ((x87->occupied & needed) != needed) flags = FP_INVALID | STACK_FAULT;
    else relation = compare_value(x87->reg[slot], right.value, &flags, ins->condition & X87_COMPARE_QUIET);
    x87->status &= ~ROUND_UP;
    unsigned unmasked = raise_flags(x87, flags);
    if (ins->condition & X87_COMPARE_EFLAGS) {
        /* Set ZF, PF and CF. Clear OF, SF and AF. */
        static const uint8_t result[] = {0, 0x01, 0x40, 0x45};
        cpu->eflags = (cpu->eflags & ~UINT32_C(0x8d5)) | result[relation];
    } else {
        static const uint16_t result[] = {0, 0x0100, 0x4000, 0x4500};
        x87->status = (uint16_t)((x87->status & ~0x4500) | result[relation]);
    }
    if (unmasked) return R86_RETURNED;
    for (unsigned count = ins->condition & X87_COMPARE_POP; count; --count)
        pop_stack(x87, top(x87));
    return R86_RETURNED;
}

static X87Rounded integer_bits(R86X87Value value, unsigned width, uint16_t cw)
{
    uint64_t limit = UINT64_C(1) << (width * 8 - 1);
    X87Rounded invalid = {limit, FP_INVALID, false};
    int exp = (value.sign_exponent & EXT_EXP) - EXT_BIAS;
    if (exp > 63) return invalid;
    bool negative = (value.sign_exponent & EXT_SIGN) != 0;
    X87Rounded integer = r86_x87_round(value.significand, 63 - exp, (cw >> 10) & 3, negative);
    if (integer.bits > limit || (!negative && integer.bits == limit)) return invalid;
    if (negative) integer.bits = UINT64_C(0) - integer.bits;
    return integer;
}

static R86Status store_integer(const Machine *m, const R86Context *cpu, R86X87 *x87,
                               const Instruction *ins, uint32_t *fault)
{
    Operand dest = ins->dst;
    uint8_t *out = r86_memory_output(m, cpu, dest, fault);
    if (!out) return R86_MEMORY_FAULT;
    unsigned slot = top(x87);
    bool occupied = (x87->occupied & (1u << slot)) != 0;
    X87Rounded integer = integer_bits(occupied ? x87->reg[slot] : r86_x87_indefinite, dest.width, control(x87));
    if (!occupied) integer.flags |= STACK_FAULT;
    x87->status &= ~ROUND_UP;
    if (raise_flags(x87, integer.flags) & FP_INVALID) return R86_RETURNED;
    if (integer.rounded_up) x87->status |= ROUND_UP;
    for (unsigned i = 0; i < dest.width; ++i) out[i] = (uint8_t)(integer.bits >> (8 * i));
    if (ins->third) pop_stack(x87, slot);
    return R86_RETURNED;
}

R86Status r86_x87_stack_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                             Operation op, uint32_t *fault)
{
    R86X87 *x87 = x87_for_step(m, cpu);
    switch (op) {
    case X87_NEGATE: case X87_ABS: return sign_operation(x87, op == X87_NEGATE);
    case X87_ARITHMETIC: return arithmetic(m, cpu, x87, ins, fault);
    case X87_EXCHANGE: return exchange(x87, ins->src.reg);
    case X87_COMPARE: return compare(m, cpu, x87, ins, fault);
    case X87_STORE_INTEGER: return store_integer(m, cpu, x87, ins, fault);
    case X87_LOG2: return logarithm(x87);
    case X87_ROUND: case X87_SQRT: return unary_math(x87, op);
    default: return R86_UNSUPPORTED;
    }
}
