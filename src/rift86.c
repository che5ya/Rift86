#include "rift86_internal.h"

#include <stdbool.h>

typedef struct {
    const uint8_t *bytes;
    size_t size;
    uint32_t base;
} GuestMemory;

typedef enum { INVALID, MOV_STACK, ADD_STACK, MOV_IMMEDIATE, NEAR_RET } Operation;

typedef struct {
    uint32_t address;
    uint8_t bytes[5]; /* Longest instruction currently decoded is B8 imm32. */
    uint8_t length;
    R86Status status;
} Instruction;

static R86Result report(const Instruction *instruction, R86Status status, uint32_t access)
{
    R86Result result = {.status = status, .instruction_address = instruction->address,
                        .access_address = access};
    for (size_t i = 0; i < instruction->length && i < sizeof result.bytes; ++i)
        result.bytes[result.byte_count++] = instruction->bytes[i];
    return result;
}

static bool contains(GuestMemory memory, uint32_t address, size_t width)
{
    if (address < memory.base)
        return false;
    size_t offset = address - memory.base;
    return offset < memory.size && width <= memory.size - offset;
}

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

/* Intel SDM Vol. 2, Ch. 2, "32-Bit Addressing Forms with the ModR/M Byte"
 * and "32-Bit Addressing Forms with the SIB Byte". 44 24 selects EAX and
 * [ESP + signed disp8] for both supported register/memory operations.
 */
static Operation decode(GuestMemory memory, Instruction *instruction)
{
    if (!fetch_byte(memory, instruction))
        return INVALID;
    switch (instruction->bytes[0]) {
    case 0xc3:
        return NEAR_RET;
    case 0xb8:
        while (instruction->length < 5) {
            if (!fetch_byte(memory, instruction))
                return INVALID;
        }
        return MOV_IMMEDIATE;
    case 0x8b:
    case 0x03:
        break;
    default:
        instruction->status = R86_UNSUPPORTED;
        return INVALID;
    }

    if (!match_byte(memory, instruction, 0x44) ||
        !match_byte(memory, instruction, 0x24) ||
        !fetch_byte(memory, instruction))
        return INVALID;
    return instruction->bytes[0] == 0x8b ? MOV_STACK : ADD_STACK;
}

static uint32_t stack_operand(uint32_t esp, uint8_t displacement)
{
    if (displacement < 128)
        return esp + displacement;
    return esp - (256u - displacement);
}

static uint32_t little_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool read_dword(GuestMemory memory, uint32_t address, uint32_t *value)
{
    if (!contains(memory, address, 4))
        return false;
    *value = little_u32(&memory.bytes[address - memory.base]);
    return true;
}

enum {
    CF = 1u << 0, PF = 1u << 2, AF = 1u << 4,
    ZF = 1u << 6, SF = 1u << 7, OF = 1u << 11
};

/* Intel SDM Vol. 2, ADD, "Operation" and "Flags Affected".
 * Parity is even parity of the low byte of the result.
 */
static void add_eax(R86Cpu *cpu, uint32_t operand)
{
    uint32_t left = cpu->eax;
    uint32_t sum = left + operand;
    uint32_t flags = cpu->eflags & ~(uint32_t)(CF | PF | AF | ZF | SF | OF);
    uint8_t parity = (uint8_t)sum;
    parity ^= parity >> 4;
    parity ^= parity >> 2;
    parity ^= parity >> 1;

    if (sum < left) flags |= CF;
    if (!(parity & 1)) flags |= PF;
    if ((sum ^ left ^ operand) & 0x10u) flags |= AF;
    if (sum == 0) flags |= ZF;
    if (sum >> 31) flags |= SF;
    if ((~(left ^ operand) & (left ^ sum)) >> 31) flags |= OF;
    cpu->eax = sum;
    cpu->eflags = flags;
}

/* Intel SDM Vol. 2, MOV r32,r/m32, MOV r32,imm32 and RET (near, no immediate).
 * Fetch and operand reads finish before the current instruction commits.
 */
static R86Result execute(R86Cpu *cpu, GuestMemory guest, GuestMemory code,
                         uint32_t return_address, uint32_t step_limit)
{
    for (; step_limit != 0; step_limit--) {
        Instruction instruction = {.address = cpu->eip, .status = R86_TRUNCATED};
        Operation op = decode(code, &instruction);
        if (op == INVALID)
            return report(&instruction, instruction.status, 0);
        if (op == MOV_IMMEDIATE) {
            cpu->eax = little_u32(&instruction.bytes[1]);
            cpu->eip += instruction.length;
            continue;
        }

        uint32_t address = cpu->esp;
        if (op != NEAR_RET)
            address = stack_operand(cpu->esp, instruction.bytes[3]);
        uint32_t value;
        if (!read_dword(guest, address, &value))
            return report(&instruction, R86_MEMORY_FAULT, address);

        if (op == NEAR_RET) {
            cpu->esp += 4;
            cpu->eip = value;
            if (value == return_address)
                return report(&instruction, R86_RETURNED, 0);
        } else {
            if (op == MOV_STACK)
                cpu->eax = value;
            else
                add_eax(cpu, value);
            cpu->eip += instruction.length;
        }
    }
    return (R86Result){.status = R86_STEP_LIMIT, .instruction_address = cpu->eip};
}

static bool fits_guest(uint32_t base, size_t size)
{
    return size == 0 || size - 1 <= UINT32_MAX - base;
}

R86Result r86_run(R86Cpu *cpu, const uint8_t *memory, size_t memory_size,
                  uint32_t return_address, uint32_t step_limit)
{
    if (cpu == NULL || (memory == NULL && memory_size != 0) || !fits_guest(0, memory_size))
        return (R86Result){.status = R86_INVALID_ARGUMENT};
    GuestMemory guest = {memory, memory_size, 0};
    return execute(cpu, guest, guest, return_address, step_limit);
}

static void write_frame(uint8_t *destination, const R86Call *call)
{
    /* Capture arguments before writing, even if they reside in guest RAM. */
    uint32_t words[R86_MAX_ARGS + 1];
    words[0] = call->return_address;
    for (size_t i = 0; i < call->arg_count; ++i)
        words[i + 1] = call->args[i];

    for (size_t i = 0; i <= call->arg_count; ++i) {
        uint32_t word = words[i];
        for (size_t byte = 0; byte < 4; ++byte)
            destination[i * 4 + byte] = (uint8_t)(word >> (byte * 8));
    }
}

static bool valid_mapping(R86Memory memory)
{
    return memory.bytes != NULL && memory.code_size <= memory.size &&
           fits_guest(memory.base, memory.size);
}

static bool valid_arguments(const R86Call *call)
{
    return call != NULL && call->arg_count <= R86_MAX_ARGS &&
           (call->arg_count == 0 || call->args != NULL);
}

R86Result r86_call_mapped_from(R86Cpu *cpu, R86Memory memory, const R86Call *call,
                               uint32_t code_rva)
{
    if (cpu == NULL)
        return (R86Result){.status = R86_INVALID_ARGUMENT};
    R86Result error = {.status = R86_INVALID_ARGUMENT, .instruction_address = cpu->eip};
    if (!valid_mapping(memory) || !valid_arguments(call) || code_rva > memory.code_size)
        return error;

    R86Call request = *call;
    uint32_t frame_size = 4u * ((uint32_t)request.arg_count + 1u);
    uint32_t caller_esp = cpu->esp;
    uint32_t frame_start = caller_esp - frame_size;
    GuestMemory guest = {memory.bytes, memory.size, memory.base};
    if (caller_esp < frame_size || !contains(guest, frame_start, frame_size)) {
        error.status = R86_MEMORY_FAULT;
        error.access_address = frame_start;
        return error;
    }

    write_frame(&memory.bytes[frame_start - memory.base], &request);
    cpu->esp = frame_start;
    GuestMemory code = {memory.bytes + code_rva, memory.code_size - code_rva,
                        memory.base + code_rva};
    R86Result result = execute(cpu, guest, code, request.return_address, request.step_limit);
    if (result.status == R86_RETURNED) {
        if (cpu->esp != frame_start + 4)
            result.status = R86_STACK_IMBALANCE;
        else
            cpu->esp = caller_esp;
    }
    return result;
}

R86Result r86_call_mapped(R86Cpu *cpu, R86Memory memory, const R86Call *call)
{
    return r86_call_mapped_from(cpu, memory, call, 0);
}

R86Result r86_call(R86Cpu *cpu, uint8_t *memory, size_t memory_size,
                   const R86Call *call)
{
    R86Memory guest = {memory, memory_size, 0, memory_size};
    return r86_call_mapped(cpu, guest, call);
}
