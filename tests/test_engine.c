#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "add_fixture.h"

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s failed\n", __func__, __LINE__, #expr); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static void check_return(const AddCase *input)
{
    uint8_t memory[MEMORY_SIZE] = {0}, original[MEMORY_SIZE];
    R86Cpu cpu = prepare_add(memory, input);
    memcpy(original, memory, sizeof original);
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 3);
    CHECK(r.status == R86_RETURNED);
    CHECK(cpu.eax == input->expected_sum);
    CHECK(cpu.eip == RETURN_ADDRESS);
    CHECK(cpu.esp == STACK + 4);
    CHECK(cpu.eflags == (0x202 | input->expected_flags));
    CHECK(memcmp(memory, original, sizeof original) == 0);
}

static void check_bad_instruction(void)
{
    uint8_t memory[MEMORY_SIZE] = {0};
    R86Cpu cpu = prepare_add(memory, &add_cases[0]);
    memory[4] = 0xcc; /* INT3 has no guest exception dispatcher. */
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 3);
    CHECK(r.status == R86_UNSUPPORTED);
    CHECK(r.instruction_address == 4 && r.byte_count == 1 && r.bytes[0] == 0xcc);
    CHECK(cpu.eip == 4 && cpu.eax == 7 && cpu.esp == STACK);
    CHECK(cpu.eflags == (0x202 | ADD_FLAGS));
}

static void check_short_instruction(void)
{
    const uint8_t memory[] = {0x8b, 0x44, 0x24};
    R86Cpu cpu = {.eax = 99};
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 1);
    CHECK(r.status == R86_TRUNCATED && r.instruction_address == 0);
    CHECK(r.byte_count == sizeof memory && memcmp(r.bytes, memory, sizeof memory) == 0);
    CHECK(cpu.eip == 0 && cpu.eax == 99);
}

static void check_immediate_move(void)
{
    const uint8_t code[] = {0xb8, 0x78, 0x56, 0x34, 0xf2};
    /* ESP deliberately has no mapped stack. MOV needs only instruction bytes. */
    R86Cpu cpu = {.esp = UINT32_MAX, .eflags = 0x8d7};
    R86Result r = r86_run(&cpu, code, sizeof code, RETURN_ADDRESS, 1);
    CHECK(r.status == R86_STEP_LIMIT && cpu.eip == sizeof code);
    CHECK(cpu.eax == UINT32_C(0xf2345678) && cpu.eflags == 0x8d7 && cpu.esp == UINT32_MAX);

    for (size_t n = 0; n < sizeof code; ++n) {
        cpu = (R86Cpu){.eax = 99, .esp = UINT32_MAX, .eflags = 0x8d7};
        r = r86_run(&cpu, code, n, RETURN_ADDRESS, 1);
        CHECK(r.status == R86_TRUNCATED && r.instruction_address == 0);
        CHECK(r.byte_count == n && memcmp(r.bytes, code, n) == 0);
        CHECK(cpu.eip == 0 && cpu.eax == 99 && cpu.eflags == 0x8d7 && cpu.esp == UINT32_MAX);
    }
}

static void check_bad_stack(void)
{
    uint8_t memory[MEMORY_SIZE] = {0};
    R86Cpu cpu = prepare_add(memory, &add_cases[0]);
    /* MOV reads the last valid dword. ADD reads just outside RAM. */
    cpu.esp = MEMORY_SIZE - 8;
    store32(memory + MEMORY_SIZE - 4, 17);
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 3);
    CHECK(r.status == R86_MEMORY_FAULT && r.access_address == MEMORY_SIZE);
    CHECK(r.instruction_address == 4 && r.byte_count == 4);
    CHECK(cpu.eip == 4 && cpu.eax == 17 && cpu.esp == MEMORY_SIZE - 8);

    cpu.eip = 8; /* RET needs all four bytes of the return address. */
    cpu.esp = MEMORY_SIZE - 3;
    r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 1);
    CHECK(r.status == R86_MEMORY_FAULT && r.access_address == MEMORY_SIZE - 3);
    CHECK(cpu.eip == 8 && cpu.esp == MEMORY_SIZE - 3);
}

static void check_indirect_move(void)
{
    /* MOV EAX,[EAX-4]; MOV EAX,[EAX]; MOV EAX,[EAX+1]. */
    uint8_t memory[24] = {0x8b,0x40,0xfc, 0x8b,0x00, 0x8b,0x40,0x01};
    store32(memory + 8, 13);
    store32(memory + 13, 23);
    R86Cpu cpu = {.eax = 12, .esp = STACK, .eflags = 0x8d7};
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 2);
    CHECK(r.status == R86_STEP_LIMIT && cpu.eip == 5 && cpu.eax == 23);
    CHECK(cpu.eflags == 0x8d7 && cpu.esp == STACK);

    r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 1);
    CHECK(r.status == R86_MEMORY_FAULT && r.access_address == 24);
    CHECK(cpu.eip == 5 && cpu.eax == 23 && cpu.eflags == 0x8d7);

    cpu.eip = 0;
    r = r86_run(&cpu, memory, 2, RETURN_ADDRESS, 1);
    CHECK(r.status == R86_TRUNCATED && r.byte_count == 2 && cpu.eax == 23);
}

static void check_step_limit(void)
{
    uint8_t memory[MEMORY_SIZE] = {0};
    R86Cpu cpu = prepare_add(memory, &add_cases[0]);
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 2);
    CHECK(r.status == R86_STEP_LIMIT && r.instruction_address == 8);
    CHECK(cpu.eip == 8 && cpu.esp == STACK && cpu.eax == 42);
}

static void check_comparison_and_branch(void)
{
    const struct { uint32_t lhs, rhs, flags; } cases[] = {
        {17, 17, PARITY | ZERO},
        {0, 1, CARRY | PARITY | AUX_CARRY | SIGN},
        {0x80000000, 1, PARITY | AUX_CARRY | OVERFLOW},
        {0x7fffffff, 0xffffffff, CARRY | PARITY | SIGN | OVERFLOW}
    };
    /* CMP EAX,rhs; JE equal; MOV EAX,1; JMP end; equal: MOV EAX,2; end: RET */
    uint8_t memory[MEMORY_SIZE] = {0x3d,0,0,0,0, 0x74,7, 0xb8,1,0,0,0,
                                   0xeb,5, 0xb8,2,0,0,0, 0xc3};
    store32(memory + STACK, RETURN_ADDRESS);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        R86Cpu cpu = {.eax = cases[i].lhs, .esp = STACK, .eflags = 0x202 | ADD_FLAGS};
        store32(memory + 1, cases[i].rhs);
        R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 1);
        CHECK(r.status == R86_STEP_LIMIT && cpu.eip == 5 && cpu.eax == cases[i].lhs);
        CHECK(cpu.eflags == (0x202 | cases[i].flags));
#if defined(__x86_64__) && defined(__GNUC__)
        /* CMP with a 32-bit operand size has the same defined status flags
         * in long mode. LAHF reads five of them and SETO records overflow. */
        uint32_t hardware;
        __asm__ volatile ("cmpl %2, %1; lahf; seto %%al"
                          : "=a"(hardware) : "r"(cases[i].lhs), "r"(cases[i].rhs) : "cc");
        CHECK((cpu.eflags & ADD_FLAGS) == (((hardware >> 8) & 0xd5u) | ((hardware & 1u) << 11)));
#endif
        r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 4);
        CHECK(r.status == R86_RETURNED && cpu.eax == (cases[i].lhs == cases[i].rhs ? 2u : 1u));
        CHECK(cpu.eflags == (0x202 | cases[i].flags));
    }
    const uint8_t backward[] = {0x75, 0xfe}; /* JNE to this same instruction. */
    R86Cpu cpu = {0};
    R86Result r = r86_run(&cpu, backward, sizeof backward, RETURN_ADDRESS, 3);
    CHECK(r.status == R86_STEP_LIMIT && cpu.eip == 0);
}

static void check_const_memory(void)
{
    /* Even when the VA is in range, the old const-memory API never writes. */
    static const uint8_t push[] = {0x50, 0, 0, 0};
    static const uint8_t store[] = {0xa3, 0, 0, 0, 0};
    R86Cpu cpu = {.esp = 4, .eax = 0xdeadbeef, .eflags = 0x246};
    R86Result r = r86_run(&cpu, push, sizeof push, RETURN_ADDRESS, 1);
    CHECK(r.status == R86_MEMORY_FAULT && r.access_address == 0 && r.bytes[0] == 0x50);
    CHECK(cpu.esp == 4 && cpu.eip == 0 && cpu.eflags == 0x246);
    r = r86_run(&cpu, store, sizeof store, RETURN_ADDRESS, 1);
    CHECK(r.status == R86_MEMORY_FAULT && r.access_address == 0 && r.bytes[0] == 0xa3);
    CHECK(cpu.eax == 0xdeadbeef && cpu.eip == 0);
}

static void check_call_boundary(void)
{
    uint8_t memory[MEMORY_SIZE] = {RIFT86_ADD_BYTES};
    const uint32_t arguments[] = {7, 35};
    const R86Call call = {.args = arguments, .arg_count = 2,
                          .return_address = RETURN_ADDRESS, .step_limit = 3};
    R86Cpu cpu = {.esp = MEMORY_SIZE};
    R86Result r = r86_call(&cpu, memory, sizeof memory, &call);
    CHECK(r.status == R86_RETURNED && cpu.eax == 42);
    CHECK(cpu.eip == RETURN_ADDRESS && cpu.esp == MEMORY_SIZE);
    const uint8_t frame[] = {0, 1, 0, 0, 7, 0, 0, 0, 35, 0, 0, 0};
    CHECK(memcmp(memory + MEMORY_SIZE - sizeof frame, frame, sizeof frame) == 0);
}

static void check_call_arity(void)
{
    uint8_t memory[MEMORY_SIZE] = {0xc3};
    R86Cpu cpu = {.esp = MEMORY_SIZE, .eax = 17};
    R86Call call = {.return_address = RETURN_ADDRESS, .step_limit = 2};
    R86Result r = r86_call(&cpu, memory, sizeof memory, &call);
    CHECK(r.status == R86_RETURNED && cpu.eax == 17);
    CHECK(cpu.eip == RETURN_ADDRESS && cpu.esp == MEMORY_SIZE);

    /* Select the eighth stack argument, then return through the same wrapper. */
    const uint8_t eighth[] = {0x8b, 0x44, 0x24, 32, 0xc3};
    const uint32_t args[] = {1, 2, 3, 4, 5, 6, 7, 0xbabe9876};
    memcpy(memory, eighth, sizeof eighth);
    call.args = args;
    call.arg_count = 8;
    cpu.eip = 0;
    r = r86_call(&cpu, memory, sizeof memory, &call);
    CHECK(r.status == R86_RETURNED && cpu.eax == args[7]);
    CHECK(cpu.eip == RETURN_ADDRESS && cpu.esp == MEMORY_SIZE);
}

static void check_internal_return(void)
{
    uint8_t memory[MEMORY_SIZE] = {0xc3, 0xcc};
    R86Cpu cpu = {.esp = STACK};
    store32(memory + STACK, 1);
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 2);
    CHECK(r.status == R86_UNSUPPORTED && r.instruction_address == 1);
    CHECK(cpu.eip == 1 && cpu.esp == STACK + 4);
}

static void check_frame_rejection(void)
{
    uint8_t memory[MEMORY_SIZE] = {RIFT86_ADD_BYTES}, original[MEMORY_SIZE];
    memcpy(original, memory, sizeof original);
    R86Cpu cpu = {.esp = MEMORY_SIZE};
    uint32_t args[] = {7, 35};
    R86Call call = {.args = args, .arg_count = 9, .step_limit = 3};
    R86Result r = r86_call(&cpu, memory, sizeof memory, &call);
    CHECK(r.status == R86_INVALID_ARGUMENT);
    CHECK(cpu.esp == MEMORY_SIZE && cpu.eip == 0);
    CHECK(memcmp(memory, original, sizeof original) == 0);
    call.arg_count = 2;
    cpu.esp = 11; /* Three words need at least 12 bytes below the stack top. */
    r = r86_call(&cpu, memory, sizeof memory, &call);
    CHECK(r.status == R86_MEMORY_FAULT);
    CHECK(cpu.esp == 11 && cpu.eip == 0);
    CHECK(memcmp(memory, original, sizeof original) == 0);
}

/* The first step loads EBP, the next takes the address EBP + EDX*4 - 3,
 * and the last reads the resulting unaligned DWORD. Splitting the run also
 * checks that all registers survive a step-limit stop. */
static void check_register_addressing(void)
{
    uint8_t ram[48] = {0xbd, 16,0,0,0, 0x8d,0x4c,0x95,0xfd, 0x8b,0x39};
    store32(ram + 25, 0xdeadbeef);
    R86Context cpu = {.reg = {[R86_EDX] = 3}, .eflags = 0x246};
    CHECK(r86_run_context(&cpu, ram, sizeof ram, 99, 2).status == R86_STEP_LIMIT);
    CHECK(cpu.eip == 9 && cpu.reg[R86_ECX] == 25 && cpu.reg[R86_EBP] == 16);
    CHECK(r86_run_context(&cpu, ram, sizeof ram, 99, 1).status == R86_STEP_LIMIT);
    CHECK(cpu.reg[R86_EDI] == 0xdeadbeef && cpu.eflags == 0x246);
    cpu.eip = 9; cpu.reg[R86_ECX] = 46;
    R86Result r = r86_run_context(&cpu, ram, sizeof ram, 99, 1);
    CHECK(r.status == R86_MEMORY_FAULT && r.access_address == 46 && cpu.eip == 9);
    CHECK(cpu.reg[R86_EDI] == 0xdeadbeef);
}

static void check_shift_and_partial_registers(void)
{
    const uint8_t guest[] = {0x0f,0xac,0xd0,1, 0xb4,0x55, 0x66,0x83,0xc0,1};
    uint32_t x = 0x80000001u, y = 1, flags = 0x202;
    R86Context cpu = {.reg = {[R86_EAX]=x, [R86_EDX]=y}, .eflags=flags};
    CHECK(r86_run_context(&cpu, guest, sizeof guest, 99, 1).status == R86_STEP_LIMIT);
    CHECK(cpu.reg[R86_EAX] == 0xc0000000 && (cpu.eflags & (SIGN|CARRY|PARITY)) == (SIGN|CARRY|PARITY));
#if defined(__x86_64__) && defined(__GNUC__)
    unsigned long native_flags;
    __asm__ volatile ("shrdl $1,%2,%0; pushfq; popq %1" : "+r"(x), "=r"(native_flags) : "r"(y) : "cc");
    CHECK(cpu.reg[R86_EAX] == x && ((cpu.eflags ^ native_flags) & (ADD_FLAGS & ~AUX_CARRY)) == 0);
#endif
    CHECK(r86_run_context(&cpu, guest, sizeof guest, 99, 2).status == R86_STEP_LIMIT);
    CHECK(cpu.reg[R86_EAX] == 0xc0005501 && cpu.reg[R86_EDX] == 1);
}

static void check_full_width_divide(void)
{
    /* EDX:EAX / ECX; quotient/remainder in EAX/EDX, as used by compiler
     * helpers for 64-bit unsigned arithmetic on an i386 target. */
    const uint8_t code[] = {0xf7,0xf1};
    R86Context cpu = {.reg={[R86_EDX]=1,[R86_EAX]=1,[R86_ECX]=3}, .eflags=0x202};
    CHECK(r86_run_context(&cpu, code, sizeof code, 99, 1).status == R86_STEP_LIMIT);
    CHECK(cpu.reg[R86_EAX] == 0x55555555 && cpu.reg[R86_EDX] == 2);
    for (unsigned divisor = 0; divisor < 2; ++divisor) {
        cpu.eip = 0; cpu.reg[R86_EDX] = 1; cpu.reg[R86_ECX] = divisor;
        R86Context original = cpu;
        R86Result r = r86_run_context(&cpu, code, sizeof code, 99, 1);
        CHECK(r.status == R86_DIVIDE_ERROR && r.instruction_address == 0);
        CHECK(memcmp(&cpu, &original, sizeof cpu) == 0);
    }
}

static void check_string_repeat(void)
{
    uint8_t ram[96] = {0xbf,0x20,0,0,0, 0xb9,3,0,0,0, 0xb8,0x34,0x12,0xfe,0xff,
                       0xf3,0xab, 0xa1,0x28,0,0,0, 0xc3};
    R86Cpu cpu = {.esp=sizeof ram, .eflags=0x246};
    R86Call call = {.return_address=0xffffffff, .step_limit=9};
    R86Result r = r86_call(&cpu, ram, sizeof ram, &call);
    CHECK(r.status == R86_RETURNED && cpu.eax == 0xfffe1234 && cpu.eflags == 0x246);
    CHECK(memcmp(ram + 32, ram + 36, 8) == 0 && ram[44] == 0);
    /* The first STOSD fits; the next faults without advancing EIP. */
    ram[1] = 88; cpu.eip = 0; cpu.esp = 80;
    r = r86_call(&cpu, ram, sizeof ram - 4, &call);
    CHECK(r.status == R86_MEMORY_FAULT && r.access_address == 92 && r.instruction_address == 15);
    CHECK(ram[88] == 0x34 && ram[91] == 0xff);
}

static void check_x87_pending_exception(void)
{
    /* FLDCW [12]; FWAIT; FNCLEX; FNSTSW AX; padding; unmask invalid operation. */
    const uint8_t code[] = {0xd9,0x2d,12,0,0,0, 0x9b, 0xdb,0xe2, 0xdf,0xe0, 0, 0x7e,0x03};
    R86Context cpu = {.reg={[R86_EAX]=0xabcdffff}, .eflags=0x246,
                      .x87={.control=0x037f, .status=0x4c65}};
    CHECK(r86_run_context(&cpu, code, sizeof code, 99, 1).status == R86_STEP_LIMIT);
    CHECK(cpu.eip == 6 && cpu.x87.status == 0xcce5);
    R86Result pending = r86_run_context(&cpu, code, sizeof code, 99, 1);
    CHECK(pending.status == R86_X87_ERROR && cpu.eip == 6);
    cpu.eip = 7;
    CHECK(r86_run_context(&cpu, code, sizeof code, 99, 2).status == R86_STEP_LIMIT);
    CHECK(cpu.reg[R86_EAX] == 0xabcd4c00 && cpu.eflags == 0x246 && cpu.x87.control == 0x037e);
#if defined(__x86_64__) && defined(__GNUC__)
    uint32_t saved[7], input[7] = {0x037f, 0x4c65, 0xffff, 0, 0, 0, 0};
    uint16_t unmask = 0x037e, native;
    __asm__ volatile ("fnstenv %0; fldenv %2; fldcw %3; fnclex; fnstsw %1; fldenv %0"
                      : "=m"(saved), "=m"(native) : "m"(input), "m"(unmask));
    /* TOP and exception flags are defined. FNCLEX leaves the condition codes undefined. */
    CHECK((native & 0xb8ff) == (cpu.x87.status & 0xb8ff));
#endif
}

int main(void)
{
    size_t count = sizeof add_cases / sizeof add_cases[0];
    for (size_t i = 0; i < count; i++)
        check_return(&add_cases[i]);
    check_register_addressing();
    check_shift_and_partial_registers();
    check_string_repeat();
    check_x87_pending_exception();
    check_full_width_divide();
    check_bad_instruction();
    check_short_instruction();
    check_immediate_move();
    check_indirect_move();
    check_bad_stack();
    check_step_limit();
    check_comparison_and_branch();
    check_const_memory();
    check_call_boundary();
    check_call_arity();
    check_frame_rejection();
    check_internal_return();
    printf("PASS: %zu addition cases, 13 instruction/return scenarios and 3 host call scenarios\n", count);
    return 0;
}
