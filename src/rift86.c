#include "rift86_internal.h"

static R86Result report(const Instruction *instruction, R86Status status, uint32_t access)
{
    R86Result result = {.status = status, .instruction_address = instruction->address,
                        .access_address = access};
    for (size_t i = 0; i < instruction->length && i < sizeof result.bytes; ++i)
        result.bytes[result.byte_count++] = instruction->bytes[i];
    return result;
}

static uint32_t add_disp8(uint32_t base, uint8_t displacement)
{
    if (displacement < 128)
        return base + displacement;
    return base - (256u - displacement);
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

typedef struct {
    GuestMemory ram, code;
    uint8_t *writable; /* NULL for the const-memory r86_run entry. */
    uint32_t frame_start;
    R86Binding binding;
} Machine;

static void store_u32(uint8_t *dst, uint32_t word)
{
    for (unsigned i = 0; i < 4; ++i)
        dst[i] = (uint8_t)(word >> (8 * i));
}

static bool write_dword(const Machine *m, uint32_t address, uint32_t value)
{
    if (!m->writable || !contains(m->ram, address, 4))
        return false;
    if (m->binding.protect_code && m->code.size) {
        if (address >= m->code.base ? address - m->code.base < m->code.size
                                    : m->code.base - address < 4)
            return false;
    }
    store_u32(m->writable + (address - m->ram.base), value);
    return true;
}

/* Intel SDM Vol. 2: MOV, ADD and PUSH, 32-bit operands and addresses. */
static bool data_step(const Machine *m, R86Cpu *cpu, const Instruction *ins,
                      Operation op, uint32_t *address)
{
    uint32_t value;
    switch (op) {
    case MOV_IMMEDIATE:
        cpu->eax = little_u32(ins->bytes + 1);
        return true;
    case CMP_IMMEDIATE:
        r86_compare_eax(cpu, little_u32(ins->bytes + 1));
        return true;
    case PUSH_EAX:
    case PUSH_IMMEDIATE:
        value = op == PUSH_EAX ? cpu->eax : little_u32(ins->bytes + 1);
        *address = cpu->esp - 4;
        if (cpu->esp < 4 || *address < m->binding.stack_min || !write_dword(m, *address, value))
            return false;
        cpu->esp = *address;
        return true;
    case STORE_ABSOLUTE:
        *address = little_u32(ins->bytes + 1);
        return write_dword(m, *address, cpu->eax);
    case LOAD_ABSOLUTE:
        *address = little_u32(ins->bytes + 1);
        return read_dword(m->ram, *address, &cpu->eax);
    case LOAD_INDIRECT:
        *address = ins->length == 2 ? cpu->eax : add_disp8(cpu->eax, ins->bytes[2]);
        return read_dword(m->ram, *address, &cpu->eax);
    case MOV_STACK:
    case ADD_STACK:
        *address = add_disp8(cpu->esp, ins->bytes[3]);
        if (!read_dword(m->ram, *address, &value))
            return false;
        if (op == MOV_STACK)
            cpu->eax = value;
        else
            r86_add_eax(cpu, value);
        return true;
    default:
        return false;
    }
}

/* FF /2 is supported for registered host imports only. Model near CALL's
 * saved return slot and the stdcall callee's RET 4*argc. A rejected dispatch
 * leaves the guest instruction, registers and stack word retryable.
 */
static bool import_step(const Machine *m, R86Cpu *cpu, const Instruction *ins, R86Result *error)
{
    uint32_t slot = little_u32(ins->bytes + 2), target;
    if (!read_dword(m->ram, slot, &target)) {
        *error = report(ins, R86_MEMORY_FAULT, slot);
        return false;
    }
    if (!m->binding.handler) {
        *error = report(ins, R86_IMPORT_FAULT, target);
        return false;
    }
    uint32_t save_at = cpu->esp - 4, prior;
    if (cpu->esp < 4 || save_at < m->binding.stack_min || cpu->esp > m->frame_start ||
        !read_dword(m->ram, save_at, &prior) || !write_dword(m, save_at, cpu->eip + ins->length)) {
        *error = report(ins, R86_MEMORY_FAULT, save_at);
        return false;
    }

    uint32_t available = (m->frame_start - cpu->esp) / 4;
    if (available > R86_MAX_IMPORT_ARGS)
        available = R86_MAX_IMPORT_ARGS;
    uint32_t argc = available, value = 0;
    int handled = m->binding.handler(m->binding.context, target, cpu->esp, &argc, &value);
    uint8_t *saved_pc = m->writable + (save_at - m->ram.base);
    if (handled <= 0 || argc > available) {
        store_u32(saved_pc, prior);
        if (!handled)
            *error = report(ins, R86_IMPORT_FAULT, target);
        else
            *error = report(ins, R86_MEMORY_FAULT, handled < 0 ? value : cpu->esp);
        return false;
    }
    cpu->eax = value;
    cpu->esp += argc * 4;
    cpu->eip = little_u32(saved_pc);
    return true;
}

static bool take_step(uint32_t *shared_budget)
{
    if (shared_budget == NULL)
        return true;
    if (*shared_budget == 0)
        return false;
    --*shared_budget;
    return true;
}

/* Intel SDM Vol. 2: Jcc and JMP relative to the following instruction.
 * A taken target must pass the normal fetch check on the next iteration. */
static void short_branch(R86Cpu *cpu, const Instruction *ins)
{
    uint8_t opcode = ins->bytes[0];
    bool zero = (cpu->eflags & (1u << 6)) != 0;
    cpu->eip += ins->length;
    if (opcode == 0xeb || (opcode == 0x74 && zero) || (opcode == 0x75 && !zero))
        cpu->eip = add_disp8(cpu->eip, ins->bytes[1]);
}

static R86Result execute(R86Cpu *cpu, const Machine *m, uint32_t return_address, uint32_t limit)
{
    for (; limit != 0 && take_step(m->binding.remaining_steps); --limit) {
        Instruction ins = {.address = cpu->eip, .status = R86_TRUNCATED};
        Operation op = r86_decode(m->code, &ins);
        if (op == INVALID)
            return report(&ins, ins.status, 0);
        if (op == IMPORT_CALL) {
            R86Result error;
            if (!import_step(m, cpu, &ins, &error))
                return error;
        } else if (op == NEAR_RET) {
            uint32_t value;
            if (!read_dword(m->ram, cpu->esp, &value))
                return report(&ins, R86_MEMORY_FAULT, cpu->esp);
            cpu->esp += 4;
            if (ins.length == 3) /* RET imm16 discards bytes after the return VA. */
                cpu->esp += ins.bytes[1] | (uint32_t)ins.bytes[2] << 8;
            cpu->eip = value;
            if (value == return_address)
                return report(&ins, R86_RETURNED, 0);
        } else if (op == SHORT_BRANCH) {
            short_branch(cpu, &ins);
        } else {
            uint32_t address = 0;
            if (!data_step(m, cpu, &ins, op, &address))
                return report(&ins, R86_MEMORY_FAULT, address);
            cpu->eip += ins.length;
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
    Machine machine = {.ram = guest, .code = guest};
    return execute(cpu, &machine, return_address, step_limit);
}

static void write_frame(uint8_t *destination, const R86Call *call)
{
    /* Capture arguments before writing, even if they reside in guest RAM. */
    uint32_t words[R86_MAX_ARGS + 1];
    words[0] = call->return_address;
    for (size_t i = 0; i < call->arg_count; ++i)
        words[i + 1] = call->args[i];

    for (size_t i = 0; i <= call->arg_count; ++i)
        store_u32(destination + i * 4, words[i]);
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
                               R86Binding binding)
{
    uint32_t code_rva = binding.code_rva;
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
    if (caller_esp < frame_size || frame_start < binding.stack_min || !contains(guest, frame_start, frame_size)) {
        error.status = R86_MEMORY_FAULT;
        error.access_address = frame_start;
        return error;
    }

    write_frame(&memory.bytes[frame_start - memory.base], &request);
    cpu->esp = frame_start;
    GuestMemory code = {memory.bytes + code_rva, memory.code_size - code_rva,
                        memory.base + code_rva};
    Machine machine = {.ram = guest, .code = code, .writable = memory.bytes,
                       .frame_start = frame_start, .binding = binding};
    R86Result result = execute(cpu, &machine, request.return_address, request.step_limit);
    if (result.status == R86_RETURNED) {
        uint32_t expected_esp = binding.callee_cleanup ? caller_esp : frame_start + 4;
        bool correct_ret = !binding.callee_cleanup ||
            (result.bytes[0] == 0xc2 && result.bytes[1] == request.arg_count * 4 && result.bytes[2] == 0);
        if (cpu->esp != expected_esp || !correct_ret)
            result.status = R86_STACK_IMBALANCE;
        else
            cpu->esp = caller_esp;
    }
    return result;
}

R86Result r86_call_mapped(R86Cpu *cpu, R86Memory memory, const R86Call *call)
{
    return r86_call_mapped_from(cpu, memory, call, (R86Binding){.stack_min = memory.base});
}

R86Result r86_call(R86Cpu *cpu, uint8_t *memory, size_t memory_size,
                   const R86Call *call)
{
    R86Memory guest = {memory, memory_size, 0, memory_size};
    return r86_call_mapped(cpu, guest, call);
}
