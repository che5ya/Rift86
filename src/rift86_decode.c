/* Original IA-32 decoder. Intel SDM Vol. 2, Ch. 2: opcode, ModR/M and SIB. */
#include "rift86_internal.h"

typedef struct {
    GuestMemory code;
    Instruction *ins;
    uint8_t width, sub;
    bool failed;
} Decoder;

static uint32_t take(Decoder *d, unsigned n)
{
    uint32_t value = 0;
    Instruction *ins = d->ins;
    for (unsigned i = 0; i < n; ++i) {
        unsigned at = ins->length;
        if (at >= sizeof ins->bytes || at > UINT32_MAX - ins->address ||
            !contains(d->code, ins->address + at, 1)) {
            d->failed = true;
            break;
        }
        uint8_t b = d->code.bytes[ins->address + at - d->code.base];
        ins->bytes[ins->length++] = b;
        value |= (uint32_t)b << (8 * i);
    }
    return value;
}

static Operand reg(unsigned id, unsigned width)
{
    return (Operand){.kind=REGISTER, .reg=(uint8_t)id, .width=(uint8_t)width};
}

static Operand imm(uint32_t value)
{
    return (Operand){.kind=IMMEDIATE, .value=value};
}

static Operand modrm(Decoder *d, uint8_t width)
{
    uint32_t b = take(d, 1), mode = b >> 6, base = b & 7;
    d->sub = (b >> 3) & 7;
    if (mode == 3)
        return reg(base, width);
    Operand rm = r86_mem(0, width);
    rm.fs = d->ins->fs;
    if (base == 4) {
        uint32_t sib = take(d, 1), index = (sib >> 3) & 7;
        rm.scale = (uint8_t)(sib >> 6);
        if (index != 4) rm.index = (uint8_t)index;
        base = sib & 7;
    }
    if (base == 5 && mode == 0)
        rm.value = take(d, 4);
    else
        rm.reg = (uint8_t)base;
    if (mode == 1) rm.value = r86_sign_extend(take(d, 1), 1);
    if (mode == 2) rm.value = take(d, 4);
    return rm;
}

static Operation pair(Decoder *d, Operation op, unsigned width, bool reverse)
{
    Operand rm = modrm(d, (uint8_t)width), r = reg(d->sub, width);
    d->ins->dst = reverse ? r : rm;
    d->ins->src = reverse ? rm : r;
    return op;
}

static const Operation arithmetic[] = {ADD, OR, ADC, SBB, AND, SUB, XOR, CMP};

static Operation binary(Decoder *d, uint8_t b)
{
    unsigned width = (b & 1) ? d->width : 1;
    Operation op = arithmetic[b >> 3];
    if ((b & 7) < 4)
        return pair(d, op, width, (b & 2) != 0);
    d->ins->dst = reg(0, width);
    d->ins->src = imm(take(d, width));
    return op;
}

static Operation extended(Decoder *d)
{
    uint8_t b = (uint8_t)take(d, 1);
    Instruction *ins = d->ins;
    ins->condition = b & 15;
    if ((b & 0xf0) == 0x80 && d->width == 4) {
        ins->src = imm(take(d, 4));
        return CONDITIONAL;
    }
    if ((b & 0xf0) == 0x90) {
        ins->dst = modrm(d, 1);
        return SETCC;
    }
    if ((b & 0xf0) == 0x40) return pair(d, CMOV, d->width, true);
    if (b == 0x1f) {
        (void)modrm(d, d->width);
        return d->sub == 0 ? NOP : INVALID;
    }
    if (b == 0xa2) return CPUID;
    if (b == 0xb0 || b == 0xb1) return pair(d, CMPXCHG, (b & 1) ? d->width : 1, false);
    if (b == 0xc0 || b == 0xc1) return pair(d, XADD, (b & 1) ? d->width : 1, false);
    if (b == 0xbc || b == 0xbd) return pair(d, b == 0xbc ? BSF : BSR, d->width, true);
    if (b >= 0xc8 && b <= 0xcf && d->width == 4) {
        ins->dst = ins->src = reg(b & 7, 4);
        return BSWAP;
    }
    if ((b & 0xe7) == 0xa3) {
        static const Operation bits[] = {BT, BTS, BTR, BTC};
        return pair(d, bits[(b - 0xa3) / 8], d->width, false);
    }
    if (b == 0xba) {
        ins->dst = modrm(d, d->width);
        if (d->sub < 4) return INVALID;
        ins->src = imm(take(d, 1));
        static const Operation bits[] = {BT, BTS, BTR, BTC};
        return bits[d->sub - 4];
    }
    if ((b == 0xa4 || b == 0xa5 || b == 0xac || b == 0xad) && d->width == 4) {
        Operation shift = (b & 8) ? SHRD : SHLD;
        pair(d, shift, 4, false);
        ins->third = !(b & 1);
        if (ins->third) ins->extra = take(d, 1);
        return shift;
    }
    if (b == 0xaf) return pair(d, IMUL, d->width, true);
    if (b == 0xb6 || b == 0xb7 || b == 0xbe || b == 0xbf) {
        ins->src = modrm(d, (b & 1) ? 2 : 1);
        ins->dst = reg(d->sub, d->width);
        return (b & 8) ? MOVSX : MOVZX;
    }
    return INVALID;
}

static Operation group(Decoder *d, uint8_t b)
{
    Instruction *ins = d->ins;
    uint8_t width = (b & 1) ? d->width : 1;
    ins->dst = modrm(d, width);
    uint8_t sub = d->sub;
    if (b == 0x80 || b == 0x81 || b == 0x83) {
        ins->src = imm(b == 0x83 ? r86_sign_extend(take(d, 1), 1) : take(d, width));
        return arithmetic[sub];
    }
    if (b == 0xfe || b == 0xff) {
        if (sub < 2) { ins->src = imm(1); return sub ? DEC : INC; }
        if (width != 4) return INVALID;
        ins->src = ins->dst;
        if (sub == 2) return CALL_INDIRECT;
        if (sub == 4) return JMP_INDIRECT;
        return sub == 6 ? PUSH : INVALID;
    }
    if (b == 0xf6 || b == 0xf7) {
        if (sub == 0) { ins->src = imm(take(d, width)); return TEST; }
        if (sub == 2) return COMPLEMENT;
        if (sub == 3) return NEGATE;
        if (sub < 4) return INVALID;
        ins->src = ins->dst;
        static const Operation wide[] = {WIDE_MUL, WIDE_IMUL, WIDE_DIV, WIDE_IDIV};
        return wide[sub-4];
    }
    if (b == 0xc6 || b == 0xc7) {
        if (sub) return INVALID;
        ins->src = imm(take(d, width));
        return MOV;
    }
    if ((b & 0xfe) == 0xc0) ins->src = imm(take(d, 1));
    else if (b & 2) ins->src = reg(R86_ECX, 1);
    else ins->src = imm(1);
    if (sub < 4) {
        static const Operation rotate[] = {ROL, ROR, RCL, RCR};
        return rotate[sub];
    }
    return sub == 4 ? SHIFT_LEFT : sub == 5 ? SHIFT_RIGHT : sub == 7 ? SHIFT_ARITH : INVALID;
}

static Operation x87_real(Instruction *ins, Operand rm, unsigned sub, uint8_t opcode)
{
    if (rm.kind == MEMORY) {
        if (opcode != 0xd9 && opcode != 0xdd) return INVALID;
        rm.width = opcode == 0xd9 ? 4 : 8;
        ins->src = ins->dst = rm;
    } else if (opcode == 0xd9) {
        if (sub == 5 && rm.reg < 7) {
            ins->src = imm(rm.reg); /* FLD1 through FLDZ. */
            return X87_LOAD_REAL;
        }
        if (sub != 0) return INVALID;
        ins->src = rm;
    } else if (opcode == 0xdd && (sub == 2 || sub == 3)) ins->dst = rm;
    else return INVALID;
    if (sub == 0) return X87_LOAD_REAL;
    if (sub == 2) return X87_STORE_REAL;
    return sub == 3 ? X87_POP_REAL : INVALID;
}

static Operation x87_binary(Instruction *ins, Operand rm, unsigned sub, uint8_t opcode)
{
    if (sub == 2 || sub == 3) return INVALID;
    Operand st0 = reg(0, 0);
    ins->dst = st0;
    ins->src = rm;
    if (rm.kind == MEMORY) {
        if (opcode == 0xde) return INVALID;
        ins->src.width = opcode == 0xd8 ? 4 : 8;
    } else if (opcode != 0xd8) {
        ins->dst = rm;
        ins->src = st0;
        if (sub >= 4) sub ^= 1; /* DC/DE reverse the noncommutative opcode pairs. */
        ins->third = opcode == 0xde;
    }
    ins->condition = (uint8_t)sub;
    return X87_ARITHMETIC;
}

static Operation x87_compare(Instruction *ins, Operand source, unsigned options)
{
    ins->src = source;
    ins->condition = (uint8_t)options;
    return X87_COMPARE;
}

static Operation x87_compare_opcode(Instruction *ins, Operand rm, unsigned sub, uint8_t opcode)
{
    if (rm.kind == MEMORY) {
        if ((opcode != 0xd8 && opcode != 0xdc) || (sub != 2 && sub != 3)) return INVALID;
        rm.width = opcode == 0xd8 ? 4 : 8;
        return x87_compare(ins, rm, sub - 2);
    }
    if (opcode == 0xd8 && (sub == 2 || sub == 3)) return x87_compare(ins, rm, sub - 2);
    if (opcode == 0xdd && (sub == 4 || sub == 5)) return x87_compare(ins, rm, X87_COMPARE_QUIET | (sub - 4));
    if ((opcode == 0xdb || opcode == 0xdf) && (sub == 5 || sub == 6)) {
        unsigned options = X87_COMPARE_EFLAGS | (opcode == 0xdf ? 1 : 0);
        if (sub == 5) options |= X87_COMPARE_QUIET;
        return x87_compare(ins, rm, options);
    }
    if (opcode == 0xde && sub == 3 && rm.reg == 1) return x87_compare(ins, rm, 2);
    if (opcode == 0xda && sub == 5 && rm.reg == 1) return x87_compare(ins, rm, X87_COMPARE_QUIET | 2);
    if (opcode == 0xd9 && sub == 4 && rm.reg == 4) return x87_compare(ins, imm(0), 0);
    return INVALID;
}

static Operation x87_integer(Instruction *ins, Operand rm, unsigned extension, uint8_t opcode)
{
    if (opcode != 0xdb && opcode != 0xdf) return INVALID;
    rm.width = opcode == 0xdb ? 4 : extension >= 5 ? 8 : 2;
    if (extension == 0 || (extension == 5 && opcode == 0xdf)) {
        ins->src = rm;
        return X87_LOAD_INTEGER;
    }
    if (extension == 2 || extension == 3 || (extension == 7 && opcode == 0xdf)) {
        ins->dst = rm;
        ins->third = extension != 2;
        return X87_STORE_INTEGER;
    }
    return INVALID;
}

static Operation x87(Decoder *d, uint8_t opcode)
{
    Operand rm = modrm(d, 2);
    Instruction *ins = d->ins;
    unsigned extension = d->sub;
    Operation op = x87_compare_opcode(ins, rm, extension, opcode);
    if (op != INVALID) return op;
    if (opcode == 0xd8 || opcode == 0xdc || opcode == 0xde)
        return x87_binary(ins, rm, extension, opcode);
    if (rm.kind == MEMORY) {
        op = x87_integer(ins, rm, extension, opcode);
        if (op != INVALID) return op;
        ins->src = ins->dst = rm;
        if (opcode == 0xd9 && extension == 5) return X87_LOAD_CONTROL;
        if (opcode == 0xd9 && extension == 7) return X87_STORE_CONTROL;
        if (opcode == 0xdd && extension == 7) return X87_STORE_STATUS;
        if (opcode == 0xdb && extension == 7) {
            ins->dst.width = 10;
            return X87_POP_REAL;
        }
    } else if (opcode == 0xdb && extension == 4) {
        if (rm.reg == 2) return X87_CLEAR;
        if (rm.reg == 3) return X87_INIT;
    } else if (opcode == 0xdf && extension == 4 && rm.reg == 0) {
        ins->dst = reg(R86_EAX, 2);
        return X87_STORE_STATUS;
    } else if (opcode == 0xd9 && extension == 2 && rm.reg == 0) {
        return X87_WAIT; /* FNOP checks for pending exceptions. */
    } else if (opcode == 0xd9 && extension == 4 && rm.reg <= 1) {
        return rm.reg ? X87_ABS : X87_NEGATE;
    } else if (opcode == 0xd9 && extension == 1) {
        ins->src = rm;
        return X87_EXCHANGE;
    } else if (opcode == 0xd9 && extension == 6 && rm.reg == 1) {
        return X87_LOG2;
    } else if (opcode == 0xd9 && extension == 7 && rm.reg == 2) {
        return X87_SQRT;
    } else if (opcode == 0xd9 && extension == 7 && rm.reg == 4) {
        return X87_ROUND;
    }
    return x87_real(ins, rm, extension, opcode);
}

static Operation simple(Decoder *d, uint8_t b)
{
    Instruction *ins = d->ins;
    unsigned w = d->width;
    if (b < 0x40 && (b & 7) < 6) return binary(d, b);
    if (b >= 0x40 && b < 0x50) {
        ins->dst = reg(b & 7, w); ins->src = imm(1);
        return b < 0x48 ? INC : DEC;
    }
    if (b >= 0x50 && b < 0x60 && w == 4) {
        ins->src = ins->dst = reg(b & 7, w);
        return b < 0x58 ? PUSH : POP;
    }
    if (b >= 0x70 && b <= 0x7f) {
        ins->src = imm(r86_sign_extend(take(d, 1), 1)); ins->condition = b & 15;
        return CONDITIONAL;
    }
    if (b >= 0x90 && b <= 0x97) {
        ins->dst = reg(0, w); ins->src = reg(b & 7, w);
        return b == 0x90 ? NOP : XCHG;
    }
    if (b >= 0xb0 && b <= 0xbf) {
        if (b < 0xb8) w = 1;
        ins->dst = reg(b & 7, w); ins->src = imm(take(d, w));
        return MOV;
    }
    if (b >= 0xd8 && b <= 0xdf) return x87(d, b);
    if ((b >= 0xa4 && b <= 0xa7) || (b >= 0xaa && b <= 0xaf)) {
        ins->condition = b;
        ins->dst.width = (uint8_t)((b & 1) ? w : 1);
        return STRING;
    }
    if (b >= 0xa0 && b <= 0xa3) {
        if (!(b & 1)) w = 1;
        Operand rm = r86_mem(take(d, 4), w), r = reg(0, w);
        rm.fs = ins->fs; ins->dst = (b & 2) ? rm : r; ins->src = (b & 2) ? r : rm;
        return MOV;
    }
    switch (b) {
    case 0x0f: return extended(d);
    case 0x98: case 0x99:
        ins->dst = reg(b == 0x98 ? R86_EAX : R86_EDX, w);
        ins->src = reg(R86_EAX, b == 0x98 ? w / 2 : w);
        return b == 0x98 ? SIGN_ACC : SIGN_PAIR;
    case 0x84: case 0x85: return pair(d, TEST, (b & 1) ? w : 1, false);
    case 0x86: case 0x87: return pair(d, XCHG, (b & 1) ? w : 1, false);
    case 0x88: case 0x89: case 0x8a: case 0x8b:
        return pair(d, MOV, (b & 1) ? w : 1, (b & 2) != 0);
    case 0x8d:
        pair(d, LEA, w, true);
        return ins->src.kind == MEMORY ? LEA : INVALID;
    case 0xa8: case 0xa9:
        w = (b & 1) ? w : 1; ins->dst = reg(0, w); ins->src = imm(take(d,w));
        return TEST;
    case 0x69: case 0x6b:
        pair(d, IMUL, w, true);
        ins->third = true; ins->extra = b == 0x69 ? take(d,w) : r86_sign_extend(take(d,1),1);
        return IMUL;
    case 0x80: case 0x81: case 0x83: case 0xc0: case 0xc1: case 0xc6: case 0xc7:
    case 0xd0: case 0xd1: case 0xd2: case 0xd3: case 0xf6: case 0xf7: case 0xfe: case 0xff:
        return group(d, b);
    case 0x68: case 0x6a:
        ins->src = imm(b == 0x68 ? take(d,w) : r86_sign_extend(take(d,1),1));
        return w == 4 ? PUSH : INVALID;
    case 0xc2: case 0xc3:
        ins->src = imm(b == 0xc2 ? take(d,2) : 0);
        return w == 4 ? NEAR_RET : INVALID;
    case 0xc9: return w == 4 ? LEAVE : INVALID;
    case 0x9c: return w == 4 ? PUSHF : INVALID;
    case 0x9d: return w == 4 ? POPF : INVALID;
    case 0x9b: return X87_WAIT;
    case 0xe8: case 0xe9: case 0xeb:
        if (w != 4) return INVALID;
        ins->src = imm(b == 0xeb ? r86_sign_extend(take(d,1),1) : take(d,4));
        return b == 0xe8 ? CALL_DIRECT : JMP_DIRECT;
    default: return INVALID;
    }
}

Operation r86_decode(GuestMemory code, Instruction *ins)
{
    Decoder d = {.code=code, .ins=ins, .width=4};
    bool lock = false;
    uint8_t b = (uint8_t)take(&d, 1);
    while (!d.failed && (b == 0x64 || b == 0x66 || b == 0xf0 || b == 0xf2 || b == 0xf3)) {
        if (b == 0x64) ins->fs = true;
        else if (b == 0x66) d.width = 2;
        else if (b == 0xf0) lock = true;
        else ins->repeat = b;
        b = (uint8_t)take(&d, 1);
    }
    Operation op = d.failed ? INVALID : simple(&d, b);
    if (d.failed) return INVALID;
    /* The runner holds its guest execution gate across the whole instruction. */
    bool lockable = op == CMPXCHG || op == INC || op == DEC || op == XADD ||
                    op == BTS || op == BTR || op == BTC;
    if (lock && (!lockable || ins->dst.kind != MEMORY || ins->repeat)) op = INVALID;
    /* F2 is BND on near control transfers when MPX is enabled. Here MPX
     * is disabled, so the encoded target and stack effects are unchanged. */
    bool bnd_branch = ins->repeat == 0xf2 && op >= CALL_DIRECT && op <= CONDITIONAL;
    if (ins->repeat && op != STRING && op != NEAR_RET && !bnd_branch) op = INVALID;
    if (op == INVALID) ins->status = R86_UNSUPPORTED;
    return op;
}
