#ifndef RIFT86_X87_MATH_H
#define RIFT86_X87_MATH_H
#include "rift86_x87.h"

typedef struct { uint64_t hi, lo; } Wide;
typedef struct { int exp; bool negative; Wide sig; } Number;

static inline bool nonzero(Wide n) { return n.hi || n.lo; }

static inline Wide shift_right(Wide n, unsigned shift)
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

static inline Wide product(uint64_t a, uint64_t b)
{
    uint64_t lower = (uint64_t)(uint32_t)a * (uint32_t)b;
    uint64_t cross = (a >> 32) * (uint32_t)b + (lower >> 32);
    uint64_t upper = (a >> 32) * (b >> 32) + (cross >> 32);
    cross = (uint32_t)cross + (uint64_t)(uint32_t)a * (b >> 32);
    return (Wide){upper + (cross >> 32), (cross << 32) | (uint32_t)lower};
}

R86_LOCAL Number r86_x87_normalize(Number n);
R86_LOCAL Number r86_x87_unpack(R86X87Value value);
R86_LOCAL Number r86_x87_add(Number a, Number b, unsigned mode);
R86_LOCAL X87Arithmetic r86_x87_pack(Number n, uint16_t cw, unsigned flags);
R86_LOCAL bool r86_x87_infinity(R86X87Value x);
R86_LOCAL bool r86_x87_nan_value(R86X87Value x);
R86_LOCAL bool r86_x87_signaling_nan(R86X87Value x);
R86_LOCAL bool r86_x87_denormal(R86X87Value x);
R86_LOCAL X87Arithmetic r86_x87_invalid(unsigned flags);
R86_LOCAL R86X87Value r86_x87_select_nan(R86X87Value a, R86X87Value b);
#endif
