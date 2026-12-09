/* Intel SDM Vol. 2, FYL2X. Use integer arithmetic for the guest's extended
 * operands and keep an extra word of precision until the final rounding. */
#include "rift86_x87_math.h"

static Wide wide_add(Wide a, Wide b)
{
    uint64_t lo = a.lo + b.lo;
    return (Wide){a.hi + b.hi + (lo < a.lo), lo};
}

static Wide wide_subtract(Wide a, Wide b)
{
    return (Wide){a.hi - b.hi - (a.lo < b.lo), a.lo - b.lo};
}

static Wide double_wide(Wide value)
{
    return (Wide){(value.hi << 1) | (value.lo >> 63), value.lo << 1};
}

static bool at_least(Wide a, Wide b)
{
    return a.hi > b.hi || (a.hi == b.hi && a.lo >= b.lo);
}

/* The upper 128 bits of the 256-bit product. */
static Wide multiply_high(Wide a, Wide b)
{
    Wide lower = product(a.lo, b.lo), upper = product(a.hi, b.hi);
    Wide cross_left = product(a.hi, b.lo), cross_right = product(a.lo, b.hi);
    Wide cross = wide_add(wide_add(cross_left, cross_right), (Wide){0, lower.hi});
    /* A carry out of the cross term belongs in the upper product word. */
    bool carry = !at_least(cross, cross_left);
    return wide_add(upper, (Wide){carry, cross.hi});
}

static Number multiply_full(Number a, Number b)
{
    return r86_x87_normalize((Number){a.exp + b.exp - EXT_BIAS + 1,
                                   a.negative != b.negative, multiply_high(a.sig, b.sig)});
}

/* Divide an integer magnitude by a 65-bit denominator, normalizing before
 * generating fractional bits so inputs next to 1 retain full precision. */
static Number normalized_ratio(uint64_t numerator, Wide denominator)
{
    Wide remainder = {0, numerator}, sig = {INTEGER_BIT, 0};
    int exp = EXT_BIAS;
    while (!at_least(remainder, denominator)) {
        remainder = double_wide(remainder);
        --exp;
    }
    remainder = wide_subtract(remainder, denominator);
    for (int bit = 126; bit >= 0 && nonzero(remainder); --bit) {
        remainder = double_wide(remainder);
        if (!at_least(remainder, denominator)) continue;
        remainder = wide_subtract(remainder, denominator);
        if (bit >= 64) sig.hi |= UINT64_C(1) << (bit - 64);
        else sig.lo |= UINT64_C(1) << bit;
    }
    return (Number){exp, false, sig};
}

static Wide divide_small(Wide value, uint16_t divisor)
{
    const uint64_t words[] = {value.hi, value.lo};
    uint64_t quotient[2] = {0};
    uint32_t remainder = 0;
    /* A 16-bit remainder and digit fit in 32 bits, including on i386. */
    for (unsigned i = 0; i < 2; ++i) {
        for (int bit = 48; bit >= 0; bit -= 16) {
            uint32_t chunk = (remainder << 16) | (uint16_t)(words[i] >> bit);
            quotient[i] |= (uint64_t)(chunk / divisor) << bit;
            remainder = chunk % divisor;
        }
    }
    return (Wide){quotient[0], quotient[1]};
}

static Number log_mantissa(uint64_t sig, bool reduce)
{
    uint64_t delta = reduce ? UINT64_C(0) - sig : sig - INTEGER_BIT;
    if (!delta) return (Number){0};
    Wide denominator = {1, reduce ? sig : sig + INTEGER_BIT};
    Number ratio = normalized_ratio(delta, denominator);
    /* For r in [1/sqrt(2), sqrt(2)], use t = (r-1)/(r+1).
     * ln(r) = 2t(1 + t^2/3 + t^4/5 + ...), with |t| < 0.172.
     * The sum after 1 fits in an unsigned fraction with 128 bits. */
    Wide fraction = shift_right(ratio.sig, (unsigned)(EXT_BIAS - ratio.exp - 1));
    Wide squared = multiply_high(fraction, fraction), correction = {0};
    /* Each power drops by more than five bits. The series needs at most 25 terms. */
    uint16_t divisor = 3;
    for (Wide term = squared; nonzero(term); term = multiply_high(term, squared), divisor += 2) {
        correction = wide_add(correction, divide_small(term, divisor));
    }
    Wide low = multiply_high(ratio.sig, correction);
    ratio.sig = wide_add(shift_right(ratio.sig, 1), shift_right(low, 1));
    ++ratio.exp;
    ratio.negative = reduce;
    ratio = r86_x87_normalize(ratio);
    /* 2/ln(2), rounded down at its 128th significant bit. */
    Number scale = {EXT_BIAS + 1, false, {UINT64_C(0xb8aa3b295c17f0bb), UINT64_C(0xbe87fed0691d3e88)}};
    return multiply_full(ratio, scale);
}

static Number logarithm(R86X87Value value)
{
    Number x = r86_x87_unpack(value);
    bool reduce = x.sig.hi > UINT64_C(0xb504f333f9de6484); /* floor(sqrt(2) * 2^63) */
    int exponent = x.exp - EXT_BIAS + reduce;
    uint64_t magnitude = (uint64_t)(exponent < 0 ? -exponent : exponent);
    Number integral = r86_x87_normalize((Number){EXT_BIAS + 63, exponent < 0, {magnitude, 0}});
    return r86_x87_add(integral, log_mantissa(x.sig.hi, reduce), 0);
}

static X87Arithmetic log_finite(R86X87Value x, R86X87Value y, uint16_t cw, unsigned flags)
{
    Number value = multiply_full(logarithm(x), r86_x87_unpack(y));
    /* FYL2X uses the full register width regardless of the precision-control bits. */
    X87Arithmetic result = r86_x87_pack(value, cw | 0x0300, flags | FP_PRECISION);
    if ((cw & FP_UNDERFLOW) && !(result.value.sign_exponent & EXT_EXP)) result.flags |= FP_UNDERFLOW;
    return result;
}

X87Arithmetic r86_x87_log2(R86X87Value x, R86X87Value y, uint16_t cw)
{
    if (r86_x87_nan_value(x) || r86_x87_nan_value(y)) {
        R86X87Value value = r86_x87_select_nan(x, y);
        value.significand |= QUIET_BIT;
        unsigned flags = (r86_x87_signaling_nan(x) || r86_x87_signaling_nan(y)) ? FP_INVALID : 0;
        return (X87Arithmetic){.value = value, .flags = flags};
    }
    bool one = x.significand == INTEGER_BIT && x.sign_exponent == EXT_BIAS;
    bool negative_log = (x.sign_exponent & EXT_EXP) < EXT_BIAS;
    bool infinite_y = r86_x87_infinity(y);
    bool infinite_x = r86_x87_infinity(x);
    uint16_t sign = (y.sign_exponent ^ (negative_log ? EXT_SIGN : 0)) & EXT_SIGN;
    R86X87Value infinity = {INTEGER_BIT, (uint16_t)(sign | EXT_EXP)};
    if ((x.significand && (x.sign_exponent & EXT_SIGN)) ||
        (!y.significand && (!x.significand || infinite_x)) || (one && infinite_y))
        return r86_x87_invalid(0);
    if (!x.significand) return (X87Arithmetic){.value = infinity, .flags = infinite_y ? 0 : FP_ZERO_DIVIDE};
    unsigned flags = (r86_x87_denormal(x) || r86_x87_denormal(y)) ? FP_DENORMAL : 0;
    if (flags & ~cw) return (X87Arithmetic){.flags = flags, .suppress = true};
    if (infinite_x || infinite_y) return (X87Arithmetic){.value = infinity, .flags = flags};
    if (one || !y.significand) return (X87Arithmetic){.value = {0, sign}, .flags = flags};
    return log_finite(x, y, cw, flags);
}
