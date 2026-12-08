/* Scalar x87 arithmetic with guest precision. Keep a second 64-bit word for
 * alignment, exact products and division remainders on the ARM32 host. */
#include "rift86_x87.h"

typedef struct { uint64_t hi, lo; } Wide;
typedef struct { int exp; bool negative; Wide sig; } Number;
typedef struct { int exp; uint64_t sig; bool inexact, up; } Rounded;

static bool nonzero(Wide n) { return n.hi || n.lo; }

static Wide shift_right(Wide n, unsigned shift)
{
    if (!shift) return n;
    if (shift >= 128) return (Wide){0, nonzero(n)};
    if (shift >= 64) {
        unsigned high = shift - 64;
        bool lost = n.lo || (high && (n.hi << (64 - high)));
        return (Wide){0, (n.hi >> high) | lost};
    }
    uint64_t lo = (n.hi << (64 - shift)) | (n.lo >> shift);
    return (Wide){n.hi >> shift, lo | ((n.lo << (64 - shift)) != 0)};
}

static Number normalize(Number n)
{
    if (!nonzero(n.sig)) return (Number){.negative = n.negative};
    if (!n.sig.hi) { n.exp -= 64; n.sig.hi = n.sig.lo; n.sig.lo = 0; }
    while (!(n.sig.hi & INTEGER_BIT)) {
        n.sig.hi = (n.sig.hi << 1) | (n.sig.lo >> 63);
        n.sig.lo <<= 1;
        --n.exp;
    }
    return n;
}

static Number unpack(R86X87Value value)
{
    int exp = value.sign_exponent & EXT_EXP;
    return normalize((Number){exp ? exp : 1, (value.sign_exponent & EXT_SIGN) != 0,
                              {value.significand, 0}});
}

static Number add(Number a, Number b, unsigned mode)
{
    if (!a.sig.hi && !b.sig.hi)
        return (Number){.negative = a.negative == b.negative ? a.negative : mode == 1};
    if (!a.sig.hi) return b;
    if (!b.sig.hi) return a;
    if (b.exp > a.exp || (b.exp == a.exp && b.sig.hi > a.sig.hi)) {
        Number t = a; a = b; b = t;
    }
    Wide low = shift_right(b.sig, (unsigned)(a.exp - b.exp));
    if (a.negative != b.negative) {
        a.sig = (Wide){a.sig.hi - low.hi - (low.lo != 0), UINT64_C(0) - low.lo};
        if (!nonzero(a.sig)) a.negative = mode == 1;
        return normalize(a);
    }
    uint64_t hi = a.sig.hi + low.hi;
    if (hi < a.sig.hi) {
        a.sig = (Wide){INTEGER_BIT | (hi >> 1), (hi << 63) | (low.lo >> 1) | (low.lo & 1)};
        ++a.exp;
    } else a.sig = (Wide){hi, low.lo};
    return a;
}

static Wide product(uint64_t a, uint64_t b)
{
    uint64_t lower = (uint64_t)(uint32_t)a * (uint32_t)b;
    uint64_t cross = (a >> 32) * (uint32_t)b + (lower >> 32);
    uint64_t upper = (a >> 32) * (b >> 32) + (cross >> 32);
    cross = (uint32_t)cross + (uint64_t)(uint32_t)a * (b >> 32);
    return (Wide){upper + (cross >> 32), (cross << 32) | (uint32_t)lower};
}

static Number multiply(Number a, Number b)
{
    Number result = {a.exp + b.exp - EXT_BIAS + 1,
                     a.negative != b.negative, product(a.sig.hi, b.sig.hi)};
    return normalize(result);
}

static Number divide(Number a, Number b)
{
    Number result = {a.exp - b.exp + EXT_BIAS, a.negative != b.negative, {INTEGER_BIT, 0}};
    uint64_t rem = a.sig.hi, denom = b.sig.hi;
    if (rem < denom) { rem <<= 1; --result.exp; }
    rem -= denom;
    for (int bit = 126; bit >= 0 && rem; --bit) {
        bool carry = (rem & INTEGER_BIT) != 0;
        rem <<= 1;
        if (!carry && rem < denom) continue;
        rem -= denom;
        if (bit >= 64) result.sig.hi |= UINT64_C(1) << (bit - 64);
        else result.sig.lo |= UINT64_C(1) << bit;
    }
    result.sig.lo |= rem != 0;
    return result;
}

static Rounded round_at(Number n, unsigned cut, unsigned mode)
{
    uint64_t unit = UINT64_C(1) << cut;
    uint64_t kept = n.sig.hi & ~(unit - 1);
    uint64_t discarded = cut ? n.sig.hi & (unit - 1) : n.sig.lo;
    uint64_t half = cut ? unit >> 1 : INTEGER_BIT;
    bool tail = cut && n.sig.lo;
    Rounded r = {n.exp, kept, discarded || tail, false};
    if (!r.inexact) return r;
    r.up = mode == 1 ? n.negative : mode == 2 ? !n.negative :
           mode == 0 && (discarded > half || (discarded == half && (tail || (kept & unit))));
    if (r.up && !(r.sig += unit)) { r.sig = INTEGER_BIT; ++r.exp; }
    return r;
}

static X87Arithmetic pack(Number n, uint16_t cw, unsigned flags)
{
    unsigned mode = (cw >> 10) & 3;
    unsigned pc = (cw >> 8) & 3;
    unsigned cut = pc == 0 ? 40 : pc == 2 ? 11 : 0;
    uint16_t sign = n.negative ? EXT_SIGN : 0;
    if (!nonzero(n.sig)) return (X87Arithmetic){{0, sign}, flags, false, false};
    Rounded r = round_at(n, cut, mode);
    if (r.exp >= EXT_EXP) {
        flags |= FP_OVERFLOW;
        if (cw & FP_OVERFLOW) {
            bool infinity = mode == 0 || (mode == 1 && n.negative) || (mode == 2 && !n.negative);
            r = infinity ? (Rounded){EXT_EXP, INTEGER_BIT, true, true} :
                           (Rounded){EXT_EXP - 1, UINT64_MAX << cut, true, false};
        } else r.exp -= 24576; /* The x87 trap receives a scaled register result. */
    } else if (r.exp <= 0) {
        if (cw & FP_UNDERFLOW) {
            n.sig = shift_right(n.sig, (unsigned)(1 - n.exp));
            n.exp = 0;
            r = round_at(n, cut, mode);
            if (r.sig & INTEGER_BIT) r.exp = 1;
            if (r.inexact) flags |= FP_UNDERFLOW;
        } else { flags |= FP_UNDERFLOW; r.exp += 24576; }
    }
    if (r.inexact) flags |= FP_PRECISION;
    return (X87Arithmetic){{r.sig, (uint16_t)(sign | r.exp)}, flags, r.up, false};
}

static bool infinity(R86X87Value x)
{
    return (x.sign_exponent & EXT_EXP) == EXT_EXP && x.significand == INTEGER_BIT;
}

static bool nan_value(R86X87Value x)
{
    return (x.sign_exponent & EXT_EXP) == EXT_EXP && x.significand != INTEGER_BIT;
}

static bool signaling_nan(R86X87Value x)
{
    return nan_value(x) && !(x.significand & QUIET_BIT);
}

static bool denormal(R86X87Value x)
{
    return !(x.sign_exponent & EXT_EXP) && x.significand && !(x.significand & INTEGER_BIT);
}

static X87Arithmetic invalid(unsigned flags)
{
    return (X87Arithmetic){{INTEGER_BIT | QUIET_BIT, EXT_SIGN | EXT_EXP},
                            (flags & ~FP_DENORMAL) | FP_INVALID, false, false};
}

static R86X87Value select_nan(R86X87Value a, R86X87Value b)
{
    if (!nan_value(a)) return b;
    if (!nan_value(b)) return a;
    if ((a.significand ^ b.significand) & QUIET_BIT) return a.significand & QUIET_BIT ? a : b;
    if (a.significand != b.significand) return a.significand > b.significand ? a : b;
    return a.sign_exponent < b.sign_exponent ? a : b;
}

static X87Arithmetic special(R86X87Value a, R86X87Value b, X87Operation op, unsigned flags)
{
    bool inf_a = infinity(a), inf_b = infinity(b);
    bool zero_a = !a.significand, zero_b = !b.significand;
    uint16_t sign = (a.sign_exponent ^ b.sign_exponent) & EXT_SIGN;
    R86X87Value inf = {INTEGER_BIT, sign | EXT_EXP};
    R86X87Value zero = {0, sign};
    if (op == FP_ADD) {
        if (inf_a && inf_b && sign) return invalid(flags);
        return (X87Arithmetic){inf_a ? a : b, flags, false, false};
    }
    if (op == FP_MUL) {
        if ((inf_a && zero_b) || (inf_b && zero_a)) return invalid(flags);
        return (X87Arithmetic){inf, flags, false, false};
    }
    if ((inf_a && inf_b) || (zero_a && zero_b)) return invalid(flags);
    if (inf_a) return (X87Arithmetic){inf, flags, false, false};
    if (inf_b || zero_a) return (X87Arithmetic){zero, flags, false, false};
    return (X87Arithmetic){inf, (flags & ~FP_DENORMAL) | FP_ZERO_DIVIDE, false, false};
}

X87Arithmetic r86_x87_arithmetic(R86X87Value left, R86X87Value right,
                                   uint16_t cw, X87Operation op, unsigned flags)
{
    if (nan_value(left) || nan_value(right)) {
        R86X87Value value = select_nan(left, right);
        if (signaling_nan(left) || signaling_nan(right)) flags |= FP_INVALID;
        value.significand |= QUIET_BIT;
        return (X87Arithmetic){value, flags & ~FP_DENORMAL, false, false};
    }
    if (op == FP_RSUB || op == FP_RDIV) {
        R86X87Value t = left; left = right; right = t;
    }
    if (op == FP_SUB || op == FP_RSUB) { right.sign_exponent ^= EXT_SIGN; op = FP_ADD; }
    if (denormal(left) || denormal(right)) flags |= FP_DENORMAL;
    if (infinity(left) || infinity(right) ||
        ((op == FP_DIV || op == FP_RDIV) && (!left.significand || !right.significand)))
        return special(left, right, op, flags);
    if ((flags & FP_DENORMAL) && !(cw & FP_DENORMAL))
        return (X87Arithmetic){.flags = flags, .suppress = true};
    Number a = unpack(left), b = unpack(right);
    Number n = op == FP_ADD ? add(a, b, (cw >> 10) & 3) :
               op == FP_MUL ? multiply(a, b) : divide(a, b);
    return pack(n, cw, flags);
}
