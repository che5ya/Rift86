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
    memory[4] = 0x90; /* Valid x86, outside this interpreter's subset. */
    R86Result r = r86_run(&cpu, memory, sizeof memory, RETURN_ADDRESS, 3);
    CHECK(r.status == R86_UNSUPPORTED);
    CHECK(r.instruction_address == 4 && r.byte_count == 1 && r.bytes[0] == 0x90);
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
    uint8_t memory[MEMORY_SIZE] = {0xc3, 0x90};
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

int main(void)
{
    size_t count = sizeof add_cases / sizeof add_cases[0];
    for (size_t i = 0; i < count; i++)
        check_return(&add_cases[i]);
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
    printf("PASS: %zu addition cases, 9 instruction/return scenarios and 3 host call scenarios\n", count);
    return 0;
}
