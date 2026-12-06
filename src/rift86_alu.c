/* Intel SDM Vol. 1, EFLAGS; Vol. 2, arithmetic, shift and Jcc descriptions. */
#include "rift86_internal.h"
enum { CF = 1, PF = 4, AF = 16, ZF = 64, SF = 128, OF = 2048 };

static uint32_t common_flags(uint32_t v, uint32_t sign)
{
    uint32_t parity = (uint8_t)v;
    parity ^= parity >> 4;
    parity ^= parity >> 2;
    parity ^= parity >> 1;
    return ((parity & 1) ? 0u : PF) | (v ? 0u : ZF) | ((v & sign) ? SF : 0u);
}

bool r86_condition(uint32_t f, uint8_t condition)
{
    bool less = ((f & SF) != 0) != ((f & OF) != 0);
    bool base;
    switch (condition >> 1) {
    case 0: base = (f & OF) != 0; break;
    case 1: base = (f & CF) != 0; break;
    case 2: base = (f & ZF) != 0; break;
    case 3: base = (f & (CF | ZF)) != 0; break;
    case 4: base = (f & SF) != 0; break;
    case 5: base = (f & PF) != 0; break;
    case 6: base = less; break;
    default: base = less || (f & ZF); break;
    }
    return base != ((condition & 1) != 0);
}

static uint32_t shift(Operation op, uint32_t v, uint32_t count, unsigned width, uint32_t *flags)
{
    count &= 31;
    if (!count)
        return v;
    unsigned bits = width * 8;
    uint32_t sign = UINT32_C(1) << (bits - 1), mask = (sign - 1) | sign;
    uint32_t x = v, carry = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (op == SHIFT_LEFT) {
            carry = (x & sign) != 0;
            x = (x << 1) & mask;
        } else {
            carry = x & 1;
            x = (x >> 1) | (op == SHIFT_ARITH ? x & sign : 0);
        }
    }
    uint32_t f = (*flags & ~(uint32_t)(CF | PF | ZF | SF)) | common_flags(x, sign) | carry;
    if (count == 1) {
        bool overflow = op == SHIFT_LEFT ? ((x & sign) != 0) != (carry != 0)
                                        : op == SHIFT_RIGHT && (v & sign);
        f = (f & ~(uint32_t)OF) | (overflow ? OF : 0u);
    }
    *flags = f;
    return x;
}

uint32_t r86_alu(Operation op, uint32_t left, uint32_t right, unsigned width, uint32_t *flags)
{
    uint32_t sign = UINT32_C(1) << (8 * width - 1), mask = sign | (sign - 1);
    left &= mask;
    right &= mask;
    if (op >= SHIFT_LEFT && op <= SHIFT_ARITH)
        return shift(op, left, right, width, flags);
    if (op == COMPLEMENT)
        return (~left) & mask;
    if (op == IMUL) {
        /* Sign extension to int64_t without shifting negative signed values. */
        int64_t a = (int64_t)(left ^ sign) - sign, b = (int64_t)(right ^ sign) - sign;
        int64_t product = a * b;
        bool overflow = product < -(int64_t)sign || product >= (int64_t)sign;
        *flags = (*flags & ~(uint32_t)(OF | CF)) | (overflow ? (OF | CF) : 0u);
        return (uint32_t)product & mask;
    }
    uint32_t f = *flags & ~(uint32_t)(CF | PF | AF | ZF | SF | OF), v;
    if (op == AND || op == TEST || op == XOR || op == OR) {
        v = op == XOR ? left ^ right : op == OR ? left | right : left & right;
    } else {
        if (op == NEGATE) { right = left; left = 0; }
        uint32_t carry = (op == ADC || op == SBB) && (*flags & CF);
        if (op == ADD || op == ADC || op == INC) {
            v = (left + right + carry) & mask;
            if (v < left || (carry && v == left)) f |= CF;
            if (~(left ^ right) & (v ^ left) & sign) f |= OF;
        } else {
            v = (left - right - carry) & mask;
            if (left < right || (carry && left == right)) f |= CF;
            if ((left ^ right) & (v ^ left) & sign) f |= OF;
        }
        if ((left ^ right ^ v) & 16) f |= AF;
        if (op == INC || op == DEC) f = (f & ~(uint32_t)CF) | (*flags & CF);
    }
    *flags = f | common_flags(v, sign);
    return v;
}

uint32_t r86_double_shift(Operation op, uint32_t dst, uint32_t src,
                          uint32_t count, uint32_t *flags)
{
    count &= 31;
    if (!count) return dst;
    uint32_t result, carry;
    if (op == SHRD) {
        result = (dst >> count) | (src << (32 - count));
        carry = (dst >> (count - 1)) & 1;
    } else {
        result = (dst << count) | (src >> (32 - count));
        carry = (dst >> (32 - count)) & 1;
    }
    uint32_t f = *flags & ~(uint32_t)(CF | PF | SF | ZF);
    if (count == 1) f = (f & ~(uint32_t)OF) | ((dst ^ result) >> 31 ? OF : 0u);
    *flags = f | carry | common_flags(result, UINT32_C(1) << 31);
    return result;
}

uint32_t r86_rotate(Operation op, uint32_t value, uint32_t count, unsigned width, uint32_t *flags)
{
    unsigned bits = width * 8;
    uint32_t sign = UINT32_C(1) << (bits - 1), mask = sign | (sign - 1), carry = *flags & CF;
    count &= 31;
    if (!count) return value;
    bool through = op == RCL || op == RCR, left = op == ROL || op == RCL;
    unsigned turns = through ? count % (bits + 1) : count;
    for (unsigned i = 0; i < turns; ++i) {
        uint32_t previous = carry;
        carry = left ? (value & sign) != 0 : value & 1;
        uint32_t rotated = through ? previous : carry;
        value = left ? ((value << 1) & mask) | rotated : (value >> 1) | (rotated ? sign : 0);
    }
    *flags = (*flags & ~(uint32_t)CF) | carry;
    if (count == 1) {
        bool high = (value & sign) != 0, next = (value & (sign >> 1)) != 0;
        bool overflow = high != (left ? carry != 0 : next);
        *flags = (*flags & ~(uint32_t)OF) | (overflow ? OF : 0u);
    }
    return value;
}

/* This division also builds on freestanding i386 without a compiler runtime
 * 64-bit division helper. A quotient overflow is #DE, just like divisor zero. */
static bool quotient(uint64_t numerator, uint32_t divisor, unsigned bits,
                     uint32_t *q, uint32_t *r)
{
    if (!divisor || (numerator >> bits) >= divisor) return false;
    if (numerator <= UINT32_MAX) {
        *q = (uint32_t)numerator / divisor;
        *r = (uint32_t)numerator % divisor;
    } else {
        uint64_t rem = numerator >> bits;
        *q = 0;
        for (unsigned i = bits; i--;) {
            rem = (rem << 1) | ((numerator >> i) & 1);
            if (rem >= divisor) { rem -= divisor; *q |= UINT32_C(1) << i; }
        }
        *r = (uint32_t)rem;
    }
    return true;
}

static bool divide_pair(uint32_t *low, uint32_t *high, uint32_t divisor, unsigned bits, bool is_signed)
{
    uint32_t sign = UINT32_C(1) << (bits - 1), mask = sign | (sign - 1);
    uint64_t pair_mask = ((uint64_t)mask << bits) | mask;
    bool neg = is_signed && ((*high & sign) != 0), neg_divisor = is_signed && ((divisor & sign) != 0);
    uint64_t numerator = ((uint64_t)*high << bits) | *low;
    if (neg) numerator = -numerator & pair_mask;
    if (neg_divisor) divisor = -divisor & mask;
    uint32_t q, r;
    if (!quotient(numerator, divisor, bits, &q, &r)) return false;
    bool neg_q = neg != neg_divisor;
    if (is_signed && q > (neg_q ? sign : sign - 1)) return false;
    *low = neg_q ? -q & mask : q;
    *high = neg ? -r & mask : r;
    return true;
}

R86Status r86_wide(R86Context *cpu, Operation op, unsigned width, uint32_t operand)
{
    unsigned bits = width * 8;
    uint32_t sign = UINT32_C(1) << (bits - 1), mask = sign | (sign - 1);
    uint32_t a = cpu->reg[R86_EAX], d = cpu->reg[R86_EDX];
    uint32_t low = a & mask, high = (width == 1 ? a >> 8 : d) & mask;
    if (op == WIDE_DIV || op == WIDE_IDIV) {
        if (!divide_pair(&low, &high, operand, bits, op == WIDE_IDIV)) return R86_DIVIDE_ERROR;
    } else {
        uint64_t product;
        bool overflow;
        if (op == WIDE_IMUL) {
            int64_t x = (int64_t)(low ^ sign) - sign, y = (int64_t)(operand ^ sign) - sign;
            int64_t signed_product = x * y;
            product = (uint64_t)signed_product;
            overflow = signed_product < -(int64_t)sign || signed_product >= sign;
        } else {
            product = (uint64_t)low * operand;
            overflow = product > mask;
        }
        low = (uint32_t)product & mask;
        high = (uint32_t)(product >> bits) & mask;
        cpu->eflags = (cpu->eflags & ~(uint32_t)(CF | OF)) | (overflow ? CF | OF : 0u);
    }
    if (width == 1) cpu->reg[R86_EAX] = (a & ~UINT32_C(0xffff)) | (high << 8) | low;
    else {
        cpu->reg[R86_EAX] = (a & ~mask) | low;
        cpu->reg[R86_EDX] = (d & ~mask) | high;
    }
    return R86_RETURNED;
}
