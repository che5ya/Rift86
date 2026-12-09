#include "rift86_internal.h"

uint32_t r86_address(const R86Context *cpu, Operand op)
{
    uint32_t addr = op.value;
    if (op.reg != NO_REG) addr += cpu->reg[op.reg];
    if (op.index != NO_REG) addr += cpu->reg[op.index] << op.scale;
    return addr;
}

static uint32_t reg_mask(unsigned width)
{
    return width == 4 ? UINT32_MAX : (UINT32_C(1) << (width * 8)) - 1;
}

static uint32_t load_bytes(const uint8_t *p, unsigned width)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < width; ++i)
        v |= (uint32_t)p[i] << (i * 8);
    return v;
}

/* FS accesses and ordinary pointers to the thread block share guest RAM. */
static bool tib_address(const R86Binding *binding, uint32_t *address, unsigned width)
{
    uint32_t offset = *address;
    if (offset > UINT32_MAX - binding->tib_va) return false;
    *address = binding->tib_va + offset;
    return offset <= binding->tib_size && width <= binding->tib_size - offset;
}

const uint8_t *r86_memory_input(const Machine *m, const R86Context *cpu, Operand op, uint32_t *fault)
{
    *fault = r86_address(cpu, op);
    if (op.fs && (!m->binding.tib_va || !tib_address(&m->binding, fault, op.width))) return NULL;
    return contains(m->ram, *fault, op.width) ? m->ram.bytes + (*fault - m->ram.base) : NULL;
}

uint8_t *r86_memory_output(const Machine *m, const R86Context *cpu, Operand op, uint32_t *fault)
{
    if (!r86_memory_input(m, cpu, op, fault) || !m->writable) return NULL;
    uint32_t guard_slot = m->binding.guard_slot;
    if (guard_slot && (*fault >= guard_slot ? *fault - guard_slot < 4
                                           : guard_slot - *fault < op.width)) return NULL;
    if (m->binding.protect_code && m->code.size &&
        (*fault >= m->code.base ? *fault - m->code.base < m->code.size
                                : m->code.base - *fault < op.width)) return NULL;
    return m->writable + (*fault - m->ram.base);
}

bool r86_read(const Machine *m, const R86Context *cpu, Operand op, uint32_t *value, uint32_t *fault)
{
    if (op.kind == MEMORY) {
        if (op.fs && !m->binding.tib_va) {
            *fault = r86_address(cpu, op);
            if (*fault || op.width != 4 || !m->binding.seh_chain) return false;
            *value = *m->binding.seh_chain;
        } else {
            const uint8_t *p = r86_memory_input(m, cpu, op, fault);
            if (!p) return false;
            *value = load_bytes(p, op.width);
        }
    } else if (op.kind == REGISTER) {
        bool high = op.width == 1 && op.reg >= 4;
        *value = (cpu->reg[high ? op.reg - 4 : op.reg] >> (high ? 8 : 0)) & reg_mask(op.width);
    } else {
        *value = op.value;
    }
    return true;
}

bool r86_write(const Machine *m, R86Context *cpu, Operand op, uint32_t v, uint32_t *fault)
{
    if (op.kind == REGISTER) {
        bool high = op.width == 1 && op.reg >= 4;
        uint32_t mask = reg_mask(op.width), *r = &cpu->reg[high ? op.reg - 4 : op.reg];
        unsigned shift = high ? 8 : 0;
        *r = (*r & ~(mask << shift)) | ((v & mask) << shift);
        return true;
    }
    if (op.fs && !m->binding.tib_va) {
        *fault = r86_address(cpu, op);
        if (*fault || op.width != 4 || !m->writable || !m->binding.seh_chain) return false;
        *m->binding.seh_chain = v;
        return true;
    }
    uint8_t *p = r86_memory_output(m, cpu, op, fault);
    if (!p) return false;
    for (unsigned i = 0; i < op.width; ++i) p[i] = (uint8_t)(v >> (8 * i));
    return true;
}

/* Intel SDM Vol. 2, CMPXCHG. This step completes while owning the guest
 * execution gate. It performs no host callbacks. */
static bool compare_exchange(const Machine *m, R86Context *cpu, const Instruction *ins,
                             uint32_t *fault)
{
    Operand accumulator = {.kind=REGISTER, .reg=R86_EAX, .width=ins->dst.width};
    uint32_t expected, current, replacement, flags = cpu->eflags;
    if (!r86_read(m, cpu, accumulator, &expected, fault) ||
        !r86_read(m, cpu, ins->dst, &current, fault) ||
        !r86_read(m, cpu, ins->src, &replacement, fault)) return false;
    bool matches = expected == current;
    r86_alu(CMP, expected, current, ins->dst.width, &flags);
    /* A mismatch still issues a write cycle. Check destination permissions
     * before committing any change to the accumulator or flags. */
    if (!r86_write(m, cpu, ins->dst, matches ? replacement : current, fault)) return false;
    if (!matches) r86_write(m, cpu, accumulator, current, fault);
    cpu->eflags = flags;
    return true;
}

/* Intel SDM Vol. 2, XCHG and XADD. XADD writes the sum last when the
 * registers alias. Store through a memory operand before changing its base. */
static bool exchange(const Machine *m, R86Context *cpu, const Instruction *ins,
                     Operation op, uint32_t *fault)
{
    uint32_t x, y, flags = cpu->eflags;
    if (!r86_read(m, cpu, ins->src, &y, fault) || !r86_read(m, cpu, ins->dst, &x, fault))
        return false;
    uint32_t value = op == XADD ? r86_alu(ADD, x, y, ins->dst.width, &flags) : y;
    if (ins->dst.kind == REGISTER) r86_write(m, cpu, ins->src, x, fault);
    if (!r86_write(m, cpu, ins->dst, value, fault)) return false;
    if (ins->dst.kind == MEMORY) r86_write(m, cpu, ins->src, x, fault);
    cpu->eflags = flags;
    return true;
}

/* Intel SDM Vol. 2, BT/BTS/BTR/BTC. A register-indexed memory bit string
 * uses a signed offset. Register destinations and immediates use modulo width. */
static bool bit_string(const Machine *m, R86Context *cpu, const Instruction *ins,
                       Operation op, uint32_t *fault)
{
    Operand dst = ins->dst;
    uint32_t offset, before;
    if (!r86_read(m, cpu, ins->src, &offset, fault)) return false;
    unsigned bits = 8u * dst.width, index = offset & (bits - 1);
    if (dst.kind == MEMORY && ins->src.kind == REGISTER) {
        int32_t signed_offset = (int32_t)r86_sign_extend(offset, dst.width);
        int32_t word = (signed_offset - (int32_t)index) / (int32_t)bits;
        dst.value += (uint32_t)(word * dst.width);
    }
    if (!r86_read(m, cpu, dst, &before, fault)) return false;
    uint32_t mask = UINT32_C(1) << index;
    if (op != BT) {
        uint32_t after = op == BTS ? before | mask : op == BTR ? before & ~mask : before ^ mask;
        if (!r86_write(m, cpu, dst, after, fault)) return false;
    }
    cpu->eflags = (cpu->eflags & ~UINT32_C(1)) | ((before & mask) != 0);
    return true;
}

bool r86_data_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                   Operation op, uint32_t *fault)
{
    uint32_t x, y, value, flags = cpu->eflags;
    if (op == NOP) return true;
    if (op == CMPXCHG) return compare_exchange(m, cpu, ins, fault);
    if (op == XCHG || op == XADD) return exchange(m, cpu, ins, op, fault);
    if (op >= BT && op <= BTC) return bit_string(m, cpu, ins, op, fault);
    if (op == CPUID) {
        /* Virtual scalar IA-32 CPU: leaf 1, no optional SIMD extensions. */
        uint32_t leaf = cpu->reg[R86_EAX];
        cpu->reg[R86_EAX] = leaf == 0 ? 1 : leaf == 1 ? 0x400 : 0;
        cpu->reg[R86_EBX] = leaf == 0 ? UINT32_C(0x74666952) : 0; /* Rift */
        cpu->reg[R86_EDX] = leaf == 0 ? UINT32_C(0x20203638) : 0; /* 86   */
        cpu->reg[R86_ECX] = leaf == 0 ? UINT32_C(0x20202020) : 0;
        return true;
    }
    if (op == LEA) value = r86_address(cpu, ins->src);
    else if (op == SETCC) value = r86_condition(flags, ins->condition);
    else {
        if (!r86_read(m, cpu, ins->src, &y, fault)) return false;
        if (op == MOV || op == MOVZX || op == CMOV) {
            if (op == CMOV && !r86_condition(flags, ins->condition)) return true;
            value = y;
        } else if (op == MOVSX || op == SIGN_ACC) value = r86_sign_extend(y, ins->src.width);
        else if (op == SIGN_PAIR) value = 0u - (y >> (8 * ins->src.width - 1));
        else if (op == BSWAP)
            value = (y >> 24) | ((y >> 8) & 0xff00) | ((y << 8) & 0xff0000) | (y << 24);
        else if (op == BSF || op == BSR) {
            if (!y) { cpu->eflags |= 64; return true; }
            flags &= ~UINT32_C(64);
            value = 0;
            if (op == BSF) while (!(y & 1)) { ++value; y >>= 1; }
            else while (y >>= 1) ++value;
        }
        else {
            if (!r86_read(m, cpu, ins->dst, &x, fault)) return false;
            if (op >= ROL && op <= RCR) {
                value = r86_rotate(op, x, y, ins->dst.width, &flags);
            } else if (op == SHLD || op == SHRD) {
                uint32_t count = ins->third ? ins->extra : cpu->reg[R86_ECX];
                value = r86_double_shift(op, x, y, count, &flags);
            } else value = r86_alu(op, ins->third ? y : x, ins->third ? ins->extra : y, ins->dst.width, &flags);
        }
    }
    if (op != CMP && op != TEST && !r86_write(m, cpu, ins->dst, value, fault)) return false;
    cpu->eflags = flags;
    return true;
}

/* Execute one complete string element per step. A fault or budget stop leaves
 * EIP at the repeat prefix and the registers identify the next element. */
bool r86_string_step(const Machine *m, R86Context *cpu, const Instruction *ins, uint32_t *fault)
{
    if (ins->repeat && !cpu->reg[R86_ECX]) {
        cpu->eip += ins->length;
        return true;
    }
    uint8_t op = ins->condition & 0xfe, width = ins->dst.width;
    Operand source = r86_mem(cpu->reg[R86_ESI], width), dest = r86_mem(cpu->reg[R86_EDI], width);
    Operand accumulator = {.kind=REGISTER, .reg=R86_EAX, .width=width};
    source.fs = ins->fs;
    uint32_t x, y, increment = (cpu->eflags & 0x400) ? 0u - width : width;
    bool from_si = op == 0xa4 || op == 0xa6 || op == 0xac;
    bool compare = op == 0xa6 || op == 0xae;
    if (!r86_read(m, cpu, from_si ? source : accumulator, &x, fault)) return false;
    if (compare) {
        if (!r86_read(m, cpu, dest, &y, fault)) return false;
        r86_alu(CMP, x, y, width, &cpu->eflags);
    } else if (!r86_write(m, cpu, op == 0xac ? accumulator : dest, x, fault)) return false;
    if (from_si) cpu->reg[R86_ESI] += increment;
    if (op != 0xac) cpu->reg[R86_EDI] += increment;
    if (ins->repeat && --cpu->reg[R86_ECX] &&
        (!compare || ((cpu->eflags & 64) != 0) == (ins->repeat == 0xf3)))
        return true;
    cpu->eip += ins->length;
    return true;
}
