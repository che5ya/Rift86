#ifndef RIFT86_X87_INTERNAL_H
#define RIFT86_X87_INTERNAL_H
#include "rift86_internal.h"

enum { FP_INVALID = 0x01, FP_DENORMAL = 0x02, FP_ZERO_DIVIDE = 0x04, FP_OVERFLOW = 0x08,
       FP_UNDERFLOW = 0x10, FP_PRECISION = 0x20, EXT_BIAS = 16383, EXT_EXP = 0x7fff, EXT_SIGN = 0x8000 };

#define INTEGER_BIT (UINT64_C(1) << 63)
#define QUIET_BIT (UINT64_C(1) << 62)

/* These operation numbers match the x87 memory-opcode extension. */
typedef enum { FP_ADD, FP_MUL, FP_SUB = 4, FP_RSUB, FP_DIV, FP_RDIV } X87Operation;

typedef struct {
    R86X87Value value;
    unsigned flags;
    bool rounded_up, suppress;
} X87Arithmetic;

R86_LOCAL X87Arithmetic r86_x87_arithmetic(R86X87Value left, R86X87Value right,
                                            uint16_t control, X87Operation op, unsigned flags);
#endif
