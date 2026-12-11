#include "rift86_internal.h"

static R86Result report(const Instruction *instruction, R86Status status, uint32_t access)
{
    R86Result result = {.status = status, .instruction_address = instruction->address,
                        .access_address = access};
    for (size_t i = 0; i < instruction->length && i < sizeof result.bytes; ++i)
        result.bytes[result.byte_count++] = instruction->bytes[i];
    return result;
}

static bool push(const Machine *m, R86Context *cpu, uint32_t v, uint32_t *fault)
{
    uint32_t esp = cpu->reg[R86_ESP];
    *fault = esp - 4;
    if (esp < 4 || *fault < m->binding.stack_min || !r86_write(m, cpu, r86_mem(*fault, 4), v, fault))
        return false;
    cpu->reg[R86_ESP] = esp - 4;
    return true;
}

static bool stack_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                       Operation op, uint32_t *fault)
{
    uint32_t v = cpu->eflags;
    if (op == PUSH || op == PUSHF) {
        if (op == PUSH && !r86_read(m, cpu, ins->src, &v, fault)) return false;
        return push(m, cpu, v, fault);
    }
    uint32_t top = cpu->reg[op == LEAVE ? R86_EBP : R86_ESP];
    if (!r86_read(m, cpu, r86_mem(top, 4), &v, fault)) return false;
    cpu->reg[R86_ESP] = top + 4;
    if (op == LEAVE) cpu->reg[R86_EBP] = v;
    else if (op == POPF) {
        /* User-mode POPFD updates arithmetic/DF/ID bits; keep reserved bit 1. */
        uint32_t mask = UINT32_C(0x200cd5);
        cpu->eflags = (cpu->eflags & ~mask) | (v & mask) | 2;
    } else cpu->reg[ins->dst.reg] = v;
    return true;
}

/* An indirect CALL pushes the return address. A JMP import thunk reuses the
 * caller's existing return slot. In both cases the C bridge sees the first
 * argument and explicitly reports how many stack words its ABI consumes. */
static R86Status import_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                             uint32_t target, bool tail, uint32_t *fault)
{
    *fault = target;
    if (!m->binding.handler) return R86_IMPORT_FAULT;
    uint32_t esp = cpu->reg[R86_ESP], slot = tail ? esp : esp - 4;
    uint32_t args = tail ? esp + 4 : esp, old;
    if ((!tail && esp < 4) || slot < m->binding.stack_min || esp > m->frame_start) {
        *fault = slot;
        return R86_MEMORY_FAULT;
    }
    Operand saved = r86_mem(slot, 4);
    if (!r86_read(m, cpu, saved, &old, fault)) return R86_MEMORY_FAULT;
    if (!tail && !r86_write(m, cpu, saved, cpu->eip + ins->length, fault)) return R86_MEMORY_FAULT;

    uint32_t ceiling = tail && esp == m->frame_start ? m->caller_esp : m->frame_start;
    uint32_t available = args <= ceiling ? (ceiling - args) / 4 : 0;
    if (available > R86_MAX_IMPORT_ARGS) available = R86_MAX_IMPORT_ARGS;
    uint32_t argc = available, value = 0;
    uint32_t *ecx = m->binding.import_ecx;
    uint32_t previous = ecx ? *ecx : 0;
    uint32_t edx = cpu->reg[R86_EDX];
    uint32_t **result_edx = m->binding.import_edx;
    uint32_t *previous_edx = result_edx ? *result_edx : NULL;
    if (ecx) *ecx = cpu->reg[R86_ECX];
    if (result_edx) *result_edx = &edx;
    int handled = m->binding.handler(m->binding.context, target, args, &argc, &value);
    if (ecx) *ecx = previous;
    if (result_edx) *result_edx = previous_edx;
    if (m->binding.exiting && *m->binding.exiting) {
        cpu->reg[R86_EAX] = *m->binding.exit_code;
        return R86_PROCESS_EXIT;
    }
    if (handled <= 0 || argc > available) {
        if (!tail) r86_write(m, cpu, saved, old, fault);
        *fault = handled < 0 ? value : !handled ? target : args;
        return !handled ? R86_IMPORT_FAULT : R86_MEMORY_FAULT;
    }
    cpu->reg[R86_EAX] = value;
    cpu->reg[R86_EDX] = edx;
    cpu->reg[R86_ESP] = args + argc * 4;
    r86_read(m, cpu, saved, &cpu->eip, fault);
    return R86_RETURNED;
}

/* i386 CFG receives the indirect destination in ECX. The check returns
 * without consuming any arguments or changing registers or flags. */
static R86Status check_guard(const Machine *m, R86Context *cpu, uint32_t next,
                            Operation op, uint32_t *fault)
{
    uint32_t destination = cpu->reg[R86_ECX];
    *fault = destination;
    if (op != CALL_INDIRECT || (!contains(m->code, destination, 1) &&
        !m->binding.guard_import(m->binding.context, destination))) return R86_CFG_FAULT;
    if (!push(m, cpu, next, fault)) return R86_MEMORY_FAULT;
    cpu->reg[R86_ESP] += 4;
    cpu->eip = next;
    return R86_RETURNED;
}

static R86Status transfer(const Machine *m, R86Context *cpu, const Instruction *ins,
                          Operation op, uint32_t *fault)
{
    uint32_t target;
    if (!r86_read(m, cpu, ins->src, &target, fault)) return R86_MEMORY_FAULT;
    uint32_t next = cpu->eip + ins->length;
    bool indirect = op == CALL_INDIRECT || op == JMP_INDIRECT;
    if (indirect && m->binding.guard_slot && target == R86_GUARD_CHECK)
        return check_guard(m, cpu, next, op, fault);
    if (indirect && !contains(m->code, target, 1))
        return import_step(m, cpu, ins, target, op == JMP_INDIRECT, fault);
    if ((op == CALL_DIRECT || op == CALL_INDIRECT) && !push(m, cpu, next, fault))
        return R86_MEMORY_FAULT;
    cpu->eip = indirect ? target : next + target;
    return R86_RETURNED;
}

static R86Status ret_status(const Machine *m, const Instruction *ins)
{
    if (!m->binding.callee_cleanup) return R86_RETURNED;
    size_t opcode = ins->bytes[0] == 0xf2 || ins->bytes[0] == 0xf3 ? 1 : 0;
    uint32_t expected = m->caller_esp - m->frame_start - 4;
    return ins->bytes[opcode] == 0xc2 && ins->src.value == expected
        ? R86_RETURNED : R86_STACK_IMBALANCE;
}

static R86Result execute(R86Context *cpu, const Machine *m, uint32_t sentinel, uint32_t limit)
{
    while (limit-- && (!m->binding.remaining_steps || *m->binding.remaining_steps != 0)) {
        if (m->binding.remaining_steps) --*m->binding.remaining_steps;
        Instruction ins = {.address = cpu->eip, .status = R86_TRUNCATED};
        if (m->binding.checkpoint && (limit & 4095) == 0) {
            m->binding.checkpoint(m->binding.context);
            if (*m->binding.exiting) {
                cpu->reg[R86_EAX] = *m->binding.exit_code;
                return report(&ins, R86_PROCESS_EXIT, 0);
            }
        }
        Operation op = r86_decode(m->code, &ins);
        uint32_t fault = 0;
        if (op == INVALID) return report(&ins, ins.status, 0);
        if (op == NEAR_RET) {
            if (!r86_read(m, cpu, r86_mem(cpu->reg[R86_ESP], 4), &cpu->eip, &fault))
                return report(&ins, R86_MEMORY_FAULT, fault);
            cpu->reg[R86_ESP] += 4 + ins.src.value;
            if (cpu->eip == sentinel) return report(&ins, ret_status(m, &ins), 0);
        } else if (op >= WIDE_MUL && op <= WIDE_IDIV) {
            uint32_t operand;
            if (!r86_read(m, cpu, ins.src, &operand, &fault))
                return report(&ins, R86_MEMORY_FAULT, fault);
            R86Status s = r86_wide(cpu, op, ins.src.width, operand);
            if (s != R86_RETURNED) return report(&ins, s, 0);
            cpu->eip += ins.length;
        } else if (op == STRING) {
            if (!r86_string_step(m, cpu, &ins, &fault))
                return report(&ins, R86_MEMORY_FAULT, fault);
        } else if (op >= X87_WAIT && op <= X87_SQRT) {
            R86Status s = r86_x87_step(m, cpu, &ins, op, &fault);
            if (s != R86_RETURNED) return report(&ins, s, fault);
            cpu->eip += ins.length;
        } else if (op == CONDITIONAL) {
            cpu->eip += ins.length;
            if (r86_condition(cpu->eflags, ins.condition)) cpu->eip += ins.src.value;
        } else if (op >= CALL_DIRECT && op <= JMP_INDIRECT) {
            R86Status s = transfer(m, cpu, &ins, op, &fault);
            if (s != R86_RETURNED) return report(&ins, s, fault);
            if (op == JMP_INDIRECT && cpu->eip == sentinel) {
                /* A jump that returns outside guest code completed a tail import.
                 * Its bridge popped the argument words. Check ESP in the caller. */
                s = m->binding.callee_cleanup && contains(m->code, sentinel, 1)
                    ? R86_STACK_IMBALANCE : R86_RETURNED;
                return report(&ins, s, 0);
            }
        } else {
            bool ok = op >= PUSH && op <= LEAVE ? stack_step(m, cpu, &ins, op, &fault)
                                                : r86_data_step(m, cpu, &ins, op, &fault);
            if (!ok) return report(&ins, R86_MEMORY_FAULT, fault);
            cpu->eip += ins.length;
        }
    }
    return (R86Result){.status = R86_STEP_LIMIT, .instruction_address = cpu->eip};
}
static bool fits_guest(uint32_t base, size_t size)
{
    return size == 0 || size - 1 <= UINT32_MAX - base;
}

R86Result r86_run_context(R86Context *cpu, const uint8_t *memory, size_t memory_size,
                          uint32_t return_address, uint32_t step_limit)
{
    if (!cpu || (!memory && memory_size) || !fits_guest(0, memory_size))
        return (R86Result){.status = R86_INVALID_ARGUMENT};
    GuestMemory guest = {memory, memory_size, 0};
    Machine machine = {.ram = guest, .code = guest};
    return execute(cpu, &machine, return_address, step_limit);
}

static R86Context expand(const R86Cpu *cpu)
{
    R86Context c = {.eip = cpu->eip, .eflags = cpu->eflags};
    c.reg[R86_EAX] = cpu->eax;
    c.reg[R86_ESP] = cpu->esp;
    return c;
}

static void project(R86Cpu *cpu, const R86Context *c)
{
    *cpu = (R86Cpu){.eip=c->eip, .eflags=c->eflags, .eax=c->reg[R86_EAX], .esp=c->reg[R86_ESP]};
}

R86Result r86_run(R86Cpu *cpu, const uint8_t *memory, size_t memory_size,
                  uint32_t return_address, uint32_t step_limit)
{
    if (!cpu) return (R86Result){.status = R86_INVALID_ARGUMENT};
    R86Context c = expand(cpu);
    R86Result r = r86_run_context(&c, memory, memory_size, return_address, step_limit);
    project(cpu, &c);
    return r;
}

static void write_frame(uint8_t *destination, const R86Call *call)
{
    /* Capture arguments before writing, even if they reside in guest RAM. */
    uint32_t words[R86_MAX_ARGS + 1];
    words[0] = call->return_address;
    for (size_t i = 0; i < call->arg_count; ++i)
        words[i + 1] = call->args[i];

    for (size_t i = 0; i <= call->arg_count; ++i)
        for (unsigned j = 0; j < 4; ++j)
            destination[i * 4 + j] = (uint8_t)(words[i] >> (j * 8));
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
                       .frame_start = frame_start, .caller_esp = caller_esp, .binding = binding};
    R86Context context = expand(cpu);
    R86Result result = execute(&context, &machine, request.return_address, request.step_limit);
    project(cpu, &context);
    if (result.status == R86_RETURNED) {
        uint32_t expected_esp = binding.callee_cleanup ? caller_esp : frame_start + 4;
        if (cpu->esp != expected_esp)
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
