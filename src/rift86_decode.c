#include "rift86_internal.h"

static bool fetch_byte(GuestMemory memory, Instruction *instruction)
{
    uint32_t start = instruction->address;
    uint8_t index = instruction->length;
    if (index > UINT32_MAX - start || !contains(memory, start + index, 1))
        return false;

    instruction->bytes[index] = memory.bytes[start + index - memory.base];
    instruction->length++;
    return true;
}

static bool match_byte(GuestMemory memory, Instruction *instruction, uint8_t expected)
{
    if (!fetch_byte(memory, instruction))
        return false;
    if (instruction->bytes[instruction->length - 1] == expected)
        return true;
    instruction->status = R86_UNSUPPORTED;
    return false;
}

static Operation finish(GuestMemory code, Instruction *instruction,
                        uint8_t length, Operation operation)
{
    while (instruction->length < length) {
        if (!fetch_byte(code, instruction))
            return INVALID;
    }
    return operation;
}

/* Intel SDM Vol. 2, Ch. 2, ModR/M and SIB tables. The MOV forms 00 and
 * 40 use [EAX] and [EAX + signed disp8]. For MOV and ADD, 44 24 uses ESP. */
static Operation decode_memory_operand(GuestMemory code, Instruction *ins)
{
    if (!fetch_byte(code, ins))
        return INVALID;
    bool mov = ins->bytes[0] == 0x8b;
    uint8_t modrm = ins->bytes[1];
    if (mov && modrm == 0x00)
        return LOAD_INDIRECT;
    if (mov && modrm == 0x40)
        return finish(code, ins, 3, LOAD_INDIRECT);
    if (modrm != 0x44) {
        ins->status = R86_UNSUPPORTED;
        return INVALID;
    }
    if (!match_byte(code, ins, 0x24))
        return INVALID;
    return finish(code, ins, 4, mov ? MOV_STACK : ADD_STACK);
}

Operation r86_decode(GuestMemory code, Instruction *instruction)
{
    if (!fetch_byte(code, instruction))
        return INVALID;
    switch (instruction->bytes[0]) {
    case 0xc3: return NEAR_RET;
    case 0xc2: return finish(code, instruction, 3, NEAR_RET);
    case 0x3d: return finish(code, instruction, 5, CMP_IMMEDIATE);
    case 0x74:
    case 0x75:
    case 0xeb: return finish(code, instruction, 2, SHORT_BRANCH);
    case 0x50: return PUSH_EAX;
    case 0x68: return finish(code, instruction, 5, PUSH_IMMEDIATE);
    case 0xb8: return finish(code, instruction, 5, MOV_IMMEDIATE);
    case 0xa1: return finish(code, instruction, 5, LOAD_ABSOLUTE);
    case 0xa3: return finish(code, instruction, 5, STORE_ABSOLUTE);
    case 0xff:
        if (!match_byte(code, instruction, 0x15))
            return INVALID;
        return finish(code, instruction, 6, IMPORT_CALL);
    case 0x8b:
    case 0x03:
        return decode_memory_operand(code, instruction);
    default:
        instruction->status = R86_UNSUPPORTED;
        return INVALID;
    }
}

enum {
    CF = 1u << 0, PF = 1u << 2, AF = 1u << 4,
    ZF = 1u << 6, SF = 1u << 7, OF = 1u << 11
};

/* Intel SDM Vol. 2: ADD and CMP (subtraction without storing the result).
 * Both update AF, PF, ZF and SF from their result in the same way. */
static uint32_t arithmetic_flags(R86Cpu *cpu, uint32_t operand, uint32_t result)
{
    uint32_t flags = cpu->eflags & ~(uint32_t)(CF | PF | AF | ZF | SF | OF);
    uint8_t parity = (uint8_t)result;
    parity ^= parity >> 4;
    parity ^= parity >> 2;
    parity ^= parity >> 1;

    if (!(parity & 1)) flags |= PF;
    if ((result ^ cpu->eax ^ operand) & 0x10u) flags |= AF;
    if (result == 0) flags |= ZF;
    if (result >> 31) flags |= SF;
    return flags;
}

void r86_add_eax(R86Cpu *cpu, uint32_t operand)
{
    uint32_t left = cpu->eax;
    uint32_t sum = left + operand;
    uint32_t flags = arithmetic_flags(cpu, operand, sum);
    if (sum < left) flags |= CF;
    if ((~(left ^ operand) & (left ^ sum)) >> 31) flags |= OF;
    cpu->eax = sum;
    cpu->eflags = flags;
}

void r86_compare_eax(R86Cpu *cpu, uint32_t operand)
{
    uint32_t left = cpu->eax;
    uint32_t difference = left - operand;
    uint32_t flags = arithmetic_flags(cpu, operand, difference);
    if (left < operand) flags |= CF;
    if (((left ^ operand) & (left ^ difference)) >> 31) flags |= OF;
    cpu->eflags = flags;
}
