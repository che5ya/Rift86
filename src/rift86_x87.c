/* Intel SDM Vol. 1, x87 registers and exceptions, and Vol. 2, FLD/FILD/FST/FSTP. */
#include "rift86_x87.h"

const R86X87Value r86_x87_indefinite = {INTEGER_BIT | QUIET_BIT, EXT_SIGN | EXT_EXP};

typedef struct { unsigned fraction; int bias; } RealFormat;

static void load_control(R86X87 *x87, uint16_t value)
{
    x87->control = (value & CONTROL_BITS) | CONTROL_BIT6;
    x87->status &= ~(EXCEPTION_SUMMARY | BUSY);
    if (x87->status & EXCEPTION_FLAGS & ~x87->control)
        x87->status |= EXCEPTION_SUMMARY | BUSY;
}

static RealFormat real_format(unsigned width)
{
    return width == 4 ? (RealFormat){23, 127} : (RealFormat){52, 1023};
}

static R86X87Value widen(uint64_t bits, RealFormat fmt, unsigned *flags)
{
    unsigned max_exp = 2 * fmt.bias + 1;
    unsigned exp = (unsigned)(bits >> fmt.fraction) & max_exp;
    uint16_t sign = (bits >> fmt.fraction) > max_exp ? EXT_SIGN : 0;
    uint64_t sig = bits << (63 - fmt.fraction) & ~INTEGER_BIT;
    if (exp == max_exp) {
        if (sig && !(sig & QUIET_BIT)) { *flags = FP_INVALID; sig |= QUIET_BIT; }
        return (R86X87Value){sig | INTEGER_BIT, sign | EXT_EXP};
    }
    if (!exp && !sig) return (R86X87Value){0, sign};
    int exponent = EXT_BIAS - fmt.bias + (int)exp;
    if (exp) sig |= INTEGER_BIT;
    else {
        *flags = FP_DENORMAL;
        ++exponent;
        while (!(sig & INTEGER_BIT)) { sig <<= 1; --exponent; }
    }
    return (R86X87Value){sig, sign | (uint16_t)exponent};
}

X87Rounded r86_x87_round(uint64_t sig, unsigned shift, unsigned mode, bool negative)
{
    uint64_t whole = shift >= 64 ? 0 : sig >> shift;
    uint64_t rest = shift >= 64 ? sig : sig & ((UINT64_C(1) << shift) - 1);
    if (!rest) return (X87Rounded){.bits = whole};
    uint64_t half = shift > 64 ? 0 : UINT64_C(1) << (shift - 1);
    bool up = mode == 1 ? negative : mode == 2 ? !negative :
              mode == 0 && half && (rest > half || (rest == half && (whole & 1)));
    return (X87Rounded){whole + up, FP_PRECISION, up};
}

static X87Rounded narrow(R86X87Value value, RealFormat fmt, uint16_t cw)
{
    uint64_t limit = UINT64_C(1) << fmt.fraction;
    unsigned max_exp = 2 * fmt.bias + 1;
    unsigned mode = (cw >> 10) & 3;
    bool negative = (value.sign_exponent & EXT_SIGN) != 0;
    uint64_t sign = negative ? (uint64_t)(max_exp + 1) * limit : 0;
    int exp = value.sign_exponent & EXT_EXP;
    if (exp == EXT_EXP) {
        uint64_t payload = (value.significand & ~INTEGER_BIT) >> (63 - fmt.fraction);
        return (X87Rounded){.bits = sign | (max_exp * limit) | payload};
    }
    if (!value.significand) return (X87Rounded){.bits = sign};
    exp += fmt.bias - EXT_BIAS;
    unsigned precision_shift = 63 - fmt.fraction;
    unsigned shift = precision_shift + (exp < 1 ? (unsigned)(1 - exp) : 0);
    X87Rounded result = r86_x87_round(value.significand, shift, mode, negative);
    if (exp < 1) {
        /* Test tininess after rounding to precision with an unbounded exponent. */
        bool tiny = exp < 0 || r86_x87_round(value.significand, precision_shift, mode, negative).bits < 2 * limit;
        if (tiny && !(cw & FP_UNDERFLOW)) return (X87Rounded){.flags = FP_UNDERFLOW};
        if (tiny && result.flags) result.flags |= FP_UNDERFLOW;
        result.bits |= sign; /* A carry into bit fraction is the smallest normal. */
        return result;
    }
    if (result.bits == 2 * limit) { ++exp; result.bits >>= 1; }
    if (exp >= (int)max_exp) {
        if (!(cw & FP_OVERFLOW)) return (X87Rounded){.flags = FP_OVERFLOW};
        bool infinity = mode == 0 || (mode == 1 && negative) || (mode == 2 && !negative);
        return (X87Rounded){sign | ((max_exp * limit) - !infinity), FP_OVERFLOW | FP_PRECISION, infinity};
    }
    result.bits = sign | ((uint64_t)exp * limit) | (result.bits & (limit - 1));
    return result;
}

static R86Status push_value(R86X87 *x87, R86X87Value value, unsigned flags)
{
    unsigned slot = (top(x87) + 7) & 7;
    x87->status &= ~ROUND_UP;
    if (x87->occupied & (1u << slot)) {
        flags = FP_INVALID | STACK_FAULT;
        x87->status |= ROUND_UP;
    }
    if (raise_flags(x87, flags) & FP_INVALID) return R86_RETURNED;
    if (flags & STACK_FAULT) value = r86_x87_indefinite;
    x87->reg[slot] = value;
    x87->occupied |= (uint8_t)(1u << slot);
    set_top(x87, slot);
    return R86_RETURNED;
}

static bool memory_bits(const Machine *m, const R86Context *cpu, Operand source,
                        uint64_t *bits, uint32_t *fault)
{
    const uint8_t *p = r86_memory_input(m, cpu, source, fault);
    if (!p) return false;
    *bits = 0;
    for (unsigned i = 0; i < source.width; ++i) *bits |= (uint64_t)p[i] << (8 * i);
    return true;
}

bool r86_x87_read_real(const Machine *m, const R86Context *cpu, Operand source,
                       X87Load *input, uint32_t *fault)
{
    uint64_t bits;
    if (!memory_bits(m, cpu, source, &bits, fault)) return false;
    input->flags = 0;
    input->value = widen(bits, real_format(source.width), &input->flags);
    return true;
}

static R86X87Value load_constant(unsigned code, uint16_t cw)
{
    /* Intel SDM Vol. 2, FLD constants. Store the lower adjacent value and
     * whether rounding the architectural constant to nearest increments it. */
    static const struct { R86X87Value lower; bool nearest_up; } constants[] = {
        {{INTEGER_BIT, EXT_BIAS}, false},                          /* 1 */
        {{UINT64_C(0xd49a784bcd1b8afe), EXT_BIAS + 1}, false},     /* log2(10) */
        {{UINT64_C(0xb8aa3b295c17f0bb), EXT_BIAS}, true},          /* log2(e) */
        {{UINT64_C(0xc90fdaa22168c234), EXT_BIAS + 1}, true},      /* pi */
        {{UINT64_C(0x9a209a84fbcff798), EXT_BIAS - 2}, true},      /* log10(2) */
        {{UINT64_C(0xb17217f7d1cf79ab), EXT_BIAS - 1}, true},      /* ln(2) */
        {{0, 0}, false}
    };
    unsigned mode = (cw >> 10) & 3;
    R86X87Value value = constants[code].lower;
    if (code > 0 && code < 6 && (mode == 2 || (!mode && constants[code].nearest_up)))
        ++value.significand;
    return value;
}

static R86Status load_real(const Machine *m, const R86Context *cpu, R86X87 *x87,
                           Operand source, uint32_t *fault)
{
    unsigned flags = 0;
    R86X87Value value = {0};
    if (source.kind == MEMORY) {
        X87Load input;
        if (!r86_x87_read_real(m, cpu, source, &input, fault)) return R86_MEMORY_FAULT;
        return push_value(x87, input.value, input.flags);
    } else if (source.kind == REGISTER) {
        unsigned index = (top(x87) + source.reg) & 7;
        value = x87->reg[index];
        if (!(x87->occupied & (1u << index))) flags = FP_INVALID | STACK_FAULT;
    } else value = load_constant(source.value, control(x87));
    return push_value(x87, value, flags);
}

static R86Status load_integer(const Machine *m, const R86Context *cpu, R86X87 *x87,
                              Operand source, uint32_t *fault)
{
    uint64_t raw;
    if (!memory_bits(m, cpu, source, &raw, fault)) return R86_MEMORY_FAULT;
    if (!raw) return push_value(x87, (R86X87Value){0}, 0);
    unsigned shift = 64 - 8 * source.width;
    uint64_t sig = raw << shift;
    bool negative = (sig & INTEGER_BIT) != 0;
    if (negative) sig = UINT64_C(0) - sig;
    unsigned exp = EXT_BIAS + 63 - shift;
    while (!(sig & INTEGER_BIT)) { sig <<= 1; --exp; }
    return push_value(x87, (R86X87Value){sig, (uint16_t)(exp | (negative ? EXT_SIGN : 0))}, 0);
}

static bool store_real_bits(R86X87 *x87, R86X87Value value, uint8_t *p, unsigned width)
{
    if (width == 10) {
        for (unsigned i = 0; i < 8; ++i) p[i] = (uint8_t)(value.significand >> (8 * i));
        p[8] = (uint8_t)value.sign_exponent;
        p[9] = (uint8_t)(value.sign_exponent >> 8);
        return true;
    }
    X87Rounded output = narrow(value, real_format(width), control(x87));
    if (output.rounded_up) x87->status |= ROUND_UP;
    if (raise_flags(x87, output.flags) & (FP_OVERFLOW | FP_UNDERFLOW)) return false;
    for (unsigned i = 0; i < width; ++i) p[i] = (uint8_t)(output.bits >> (8 * i));
    return true;
}

static R86Status store_real(const Machine *m, const R86Context *cpu, R86X87 *x87,
                            Operand dest, uint32_t *fault, bool pop)
{
    uint8_t *p = dest.kind == MEMORY ? r86_memory_output(m, cpu, dest, fault) : NULL;
    if (dest.kind == MEMORY && !p) return R86_MEMORY_FAULT;
    unsigned slot = top(x87);
    bool occupied = (x87->occupied & (1u << slot)) != 0;
    R86X87Value value = occupied ? x87->reg[slot] : r86_x87_indefinite;
    x87->status &= ~ROUND_UP;
    if (!occupied && raise_flags(x87, FP_INVALID | STACK_FAULT)) return R86_RETURNED;
    if (p) {
        if (!store_real_bits(x87, value, p, dest.width)) return R86_RETURNED;
    } else {
        unsigned index = (slot + dest.reg) & 7;
        x87->reg[index] = value;
        x87->occupied |= (uint8_t)(1u << index);
    }
    if (pop) pop_stack(x87, slot);
    return R86_RETURNED;
}

R86Status r86_x87_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                       Operation op, uint32_t *fault)
{
    R86X87 *x87 = x87_for_step(m, cpu);
    if ((op == X87_WAIT || op == X87_LOAD_CONTROL || op >= X87_LOAD_REAL) &&
        (x87->status & EXCEPTION_SUMMARY))
        return R86_X87_ERROR;
    uint32_t value;
    switch (op) {
    case X87_WAIT: return R86_RETURNED;
    case X87_CLEAR:
        x87->status &= ~UINT16_C(0x80ff); /* Exception flags, stack fault, summary and busy. */
        return R86_RETURNED;
    case X87_INIT:
        *x87 = (R86X87){.control=RESET_CONTROL};
        return R86_RETURNED;
    case X87_LOAD_CONTROL:
        if (!r86_read(m, cpu, ins->src, &value, fault)) return R86_MEMORY_FAULT;
        load_control(x87, (uint16_t)value);
        return R86_RETURNED;
    case X87_STORE_CONTROL:
        value = control(x87);
        break;
    case X87_STORE_STATUS:
        value = x87->status;
        break;
    case X87_LOAD_REAL: return load_real(m, cpu, x87, ins->src, fault);
    case X87_LOAD_INTEGER: return load_integer(m, cpu, x87, ins->src, fault);
    case X87_STORE_REAL: case X87_POP_REAL:
        return store_real(m, cpu, x87, ins->dst, fault, op == X87_POP_REAL);
    case X87_NEGATE: case X87_ABS: case X87_ARITHMETIC:
    case X87_EXCHANGE: case X87_COMPARE: case X87_STORE_INTEGER: case X87_LOG2: case X87_ROUND: case X87_SQRT:
        return r86_x87_stack_step(m, cpu, ins, op, fault);
    default: return R86_UNSUPPORTED;
    }
    return r86_write(m, cpu, ins->dst, value, fault) ? R86_RETURNED : R86_MEMORY_FAULT;
}
