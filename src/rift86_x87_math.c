/* Scalar x87 arithmetic with guest precision. Keep a second 64-bit word for
 * alignment, exact products and division remainders on the ARM32 host. */
#include "rift86_x87_math.h"

typedef struct { int exp; uint64_t sig; bool inexact, up; } Rounded;

Number r86_x87_normalize(Number n)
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

Number r86_x87_unpack(R86X87Value value)
{
    int exp = value.sign_exponent & EXT_EXP;
    return r86_x87_normalize((Number){exp ? exp : 1, (value.sign_exponent & EXT_SIGN) != 0,
                              {value.significand, 0}});
}

Number r86_x87_add(Number a, Number b, unsigned mode)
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
        return r86_x87_normalize(a);
    }
    uint64_t hi = a.sig.hi + low.hi;
    if (hi < a.sig.hi) {
        a.sig = (Wide){INTEGER_BIT | (hi >> 1), (hi << 63) | (low.lo >> 1) | (low.lo & 1)};
        ++a.exp;
    } else a.sig = (Wide){hi, low.lo};
    return a;
}

static Number multiply(Number a, Number b)
{
    Number result = {a.exp + b.exp - EXT_BIAS + 1,
                     a.negative != b.negative, product(a.sig.hi, b.sig.hi)};
    return r86_x87_normalize(result);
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

X87Arithmetic r86_x87_pack(Number n, uint16_t cw, unsigned flags)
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

bool r86_x87_infinity(R86X87Value x)
{
    return (x.sign_exponent & EXT_EXP) == EXT_EXP && x.significand == INTEGER_BIT;
}

bool r86_x87_nan_value(R86X87Value x)
{
    return (x.sign_exponent & EXT_EXP) == EXT_EXP && x.significand != INTEGER_BIT;
}

bool r86_x87_signaling_nan(R86X87Value x)
{
    return r86_x87_nan_value(x) && !(x.significand & QUIET_BIT);
}

bool r86_x87_denormal(R86X87Value x)
{
    return !(x.sign_exponent & EXT_EXP) && x.significand && !(x.significand & INTEGER_BIT);
}

X87Arithmetic r86_x87_invalid(unsigned flags)
{
    return (X87Arithmetic){{INTEGER_BIT | QUIET_BIT, EXT_SIGN | EXT_EXP},
                            (flags & ~FP_DENORMAL) | FP_INVALID, false, false};
}

R86X87Value r86_x87_select_nan(R86X87Value a, R86X87Value b)
{
    if (!r86_x87_nan_value(a)) return b;
    if (!r86_x87_nan_value(b)) return a;
    if ((a.significand ^ b.significand) & QUIET_BIT) return a.significand & QUIET_BIT ? a : b;
    if (a.significand != b.significand) return a.significand > b.significand ? a : b;
    return a.sign_exponent < b.sign_exponent ? a : b;
}

static X87Arithmetic special(R86X87Value a, R86X87Value b, X87Operation op, unsigned flags)
{
    bool inf_a = r86_x87_infinity(a), inf_b = r86_x87_infinity(b);
    bool zero_a = !a.significand, zero_b = !b.significand;
    uint16_t sign = (a.sign_exponent ^ b.sign_exponent) & EXT_SIGN;
    R86X87Value inf = {INTEGER_BIT, sign | EXT_EXP};
    R86X87Value zero = {0, sign};
    if (op == FP_ADD) {
        if (inf_a && inf_b && sign) return r86_x87_invalid(flags);
        return (X87Arithmetic){inf_a ? a : b, flags, false, false};
    }
    if (op == FP_MUL) {
        if ((inf_a && zero_b) || (inf_b && zero_a)) return r86_x87_invalid(flags);
        return (X87Arithmetic){inf, flags, false, false};
    }
    if ((inf_a && inf_b) || (zero_a && zero_b)) return r86_x87_invalid(flags);
    if (inf_a) return (X87Arithmetic){inf, flags, false, false};
    if (inf_b || zero_a) return (X87Arithmetic){zero, flags, false, false};
    return (X87Arithmetic){inf, (flags & ~FP_DENORMAL) | FP_ZERO_DIVIDE, false, false};
}

X87Arithmetic r86_x87_arithmetic(R86X87Value left, R86X87Value right,
                                   uint16_t cw, X87Operation op, unsigned flags)
{
    if (r86_x87_nan_value(left) || r86_x87_nan_value(right)) {
        R86X87Value value = r86_x87_select_nan(left, right);
        if (r86_x87_signaling_nan(left) || r86_x87_signaling_nan(right)) flags |= FP_INVALID;
        value.significand |= QUIET_BIT;
        return (X87Arithmetic){value, flags & ~FP_DENORMAL, false, false};
    }
    if (op == FP_RSUB || op == FP_RDIV) {
        R86X87Value t = left; left = right; right = t;
    }
    if (op == FP_SUB || op == FP_RSUB) { right.sign_exponent ^= EXT_SIGN; op = FP_ADD; }
    if (r86_x87_denormal(left) || r86_x87_denormal(right)) flags |= FP_DENORMAL;
    if (r86_x87_infinity(left) || r86_x87_infinity(right) ||
        ((op == FP_DIV || op == FP_RDIV) && (!left.significand || !right.significand)))
        return special(left, right, op, flags);
    if ((flags & FP_DENORMAL) && !(cw & FP_DENORMAL))
        return (X87Arithmetic){.flags = flags, .suppress = true};
    Number a = r86_x87_unpack(left), b = r86_x87_unpack(right);
    Number n = op == FP_ADD ? r86_x87_add(a, b, (cw >> 10) & 3) :
               op == FP_MUL ? multiply(a, b) : divide(a, b);
    return r86_x87_pack(n, cw, flags);
}

X87Arithmetic r86_x87_integral(R86X87Value value, uint16_t cw)
{
    if (r86_x87_signaling_nan(value)) {
        value.significand |= QUIET_BIT;
        return (X87Arithmetic){.value = value, .flags = FP_INVALID};
    }
    int exp = (value.sign_exponent & EXT_EXP) - EXT_BIAS;
    if (!value.significand || exp >= 63) return (X87Arithmetic){.value = value};
    unsigned flags = r86_x87_denormal(value) ? FP_DENORMAL : 0;
    if (flags & ~cw) return (X87Arithmetic){.flags = flags, .suppress = true};
    uint16_t sign = value.sign_exponent & EXT_SIGN;
    X87Rounded integer = r86_x87_round(value.significand, 63 - exp, (cw >> 10) & 3, sign != 0);
    Number normalized = r86_x87_normalize((Number){EXT_BIAS + 63, sign != 0, {integer.bits, 0}});
    return (X87Arithmetic){.value = {normalized.sig.hi, (uint16_t)(sign | normalized.exp)},
                           .flags = flags | integer.flags, .rounded_up = integer.rounded_up};
}

/* Intel SDM Vol. 2, FSQRT. Compute the leading 64 bits of the root
 * using exact integer squares. The remainder decides rounding and #P. */
static Number square_root(Number input)
{
    int exponent = input.exp - EXT_BIAS;
    unsigned odd = (unsigned)exponent & 1;
    uint64_t sig = input.sig.hi;
    Wide radicand = odd ? (Wide){sig, 0} : (Wide){sig >> 1, sig << 63};
    uint64_t root = INTEGER_BIT;
    for (uint64_t bit = INTEGER_BIT >> 1; bit; bit >>= 1) {
        uint64_t candidate = root | bit;
        Wide square = product(candidate, candidate);
        if (square.hi < radicand.hi || (square.hi == radicand.hi && square.lo <= radicand.lo))
            root = candidate;
    }
    Wide square = product(root, root);
    Wide remainder = {radicand.hi - square.hi - (radicand.lo < square.lo), radicand.lo - square.lo};
    /* (root + 1/2)^2 is root^2 + root + 1/4. The integer radicand
     * cannot tie, so the low word only needs a halfway and sticky bit. */
    uint64_t low = remainder.hi || remainder.lo > root ? INTEGER_BIT : 0;
    low |= nonzero(remainder);
    return (Number){(exponent - (int)odd) / 2 + EXT_BIAS, false, {root, low}};
}

X87Arithmetic r86_x87_sqrt(R86X87Value value, uint16_t cw)
{
    unsigned exp = value.sign_exponent & EXT_EXP;
    if (exp && !(value.significand & INTEGER_BIT)) return r86_x87_invalid(0);
    if (r86_x87_nan_value(value)) {
        unsigned flags = r86_x87_signaling_nan(value) ? FP_INVALID : 0;
        value.significand |= QUIET_BIT;
        return (X87Arithmetic){.value = value, .flags = flags};
    }
    if (!value.significand) return (X87Arithmetic){.value = value};
    if (value.sign_exponent & EXT_SIGN) return r86_x87_invalid(0);
    if (r86_x87_infinity(value)) return (X87Arithmetic){.value = value};
    /* Native FSQRT also reports #D for extended pseudo-denormals. */
    unsigned flags = !exp ? FP_DENORMAL : 0;
    if (flags && !(cw & FP_DENORMAL)) return (X87Arithmetic){.flags = flags, .suppress = true};
    return r86_x87_pack(square_root(r86_x87_unpack(value)), cw, flags);
}
