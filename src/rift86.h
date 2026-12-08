#ifndef RIFT86_H
#define RIFT86_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t eax;
    uint32_t eip;
    uint32_t esp;
    uint32_t eflags;
} R86Cpu;

typedef enum {
    R86_RETURNED,
    R86_UNSUPPORTED,
    R86_TRUNCATED,
    R86_MEMORY_FAULT,
    R86_STEP_LIMIT,
    R86_INVALID_ARGUMENT,
    R86_STACK_IMBALANCE,
    R86_IMPORT_FAULT,
    R86_CALLBACK_LIMIT,
    R86_PROCESS_EXIT,
    R86_DIVIDE_ERROR,
    R86_CFG_FAULT,
    R86_X87_ERROR
} R86Status;

typedef struct {
    R86Status status;
    uint32_t instruction_address;
    uint32_t access_address; /* Memory VA, unhandled import token, or rejected CFG target. */
    uint8_t bytes[4];        /* First four bytes fetched at instruction_address. */
    uint8_t byte_count;
} R86Result;

/* The host validates its target, argument count and pointed-to guest data
 * before performing the API operation. args_va addresses the first DWORD.
 * On entry *argc limits the number of argument words available. On success
 * return 1 with consumed argc and EAX in *value. Return 0 for unknown target,
 * or -1 with *value set to the guest VA of an invalid access.
 */
typedef int (*R86ImportHandler)(void *context, uint32_t target, uint32_t args_va,
                                uint32_t *argc, uint32_t *value);

/* Run the supported IA-32 instructions with 32-bit operands and addresses.
 * EIP and ESP are offsets in memory. The caller supplies initial EFLAGS and
 * lays out [return address, arguments...] at ESP. A near RET to return_address
 * pops the return address; the caller still owns the arguments. On failure,
 * cpu describes the state immediately before the failing instruction.
 */
R86Result r86_run(R86Cpu *cpu, const uint8_t *memory, size_t memory_size,
                  uint32_t return_address, uint32_t step_limit);

/* Full general-register context for resumable, read-only IA-32 execution.
 * Register array order follows the Intel ModR/M register encoding. */
enum { R86_EAX, R86_ECX, R86_EDX, R86_EBX, R86_ESP, R86_EBP, R86_ESI, R86_EDI };
typedef struct {
    uint64_t significand;   /* Explicit integer bit, as in the x87 register format. */
    uint16_t sign_exponent;
} R86X87Value;
typedef struct {
    uint16_t control, status; /* Zero-initialized control selects the x87 reset word. */
    uint8_t occupied;         /* One bit per physical register. TOP lives in status. */
    R86X87Value reg[8];
} R86X87;
typedef struct {
    uint32_t reg[8], eip, eflags;
    R86X87 x87;
} R86Context;
R86Result r86_run_context(R86Context *cpu, const uint8_t *memory, size_t memory_size,
                          uint32_t return_address, uint32_t step_limit);

enum { R86_MAX_ARGS = 8, R86_MAX_IMPORT_ARGS = 12, R86_NT_TIB_SIZE = 28 };

typedef struct {
    const uint32_t *args;
    size_t arg_count;
    uint32_t return_address;
    uint32_t step_limit;
} R86Call;

typedef struct {
    uint8_t *bytes;
    size_t size;
    uint32_t base;    /* Guest VA of bytes[0]. All size bytes must fit IA-32. */
    size_t code_size; /* Only this prefix is available for instruction fetch. */
} R86Memory;

/* Call the guest function at EIP. ESP is the exclusive top of its available
 * stack. The host writes the cdecl frame into guest RAM, then on a balanced
 * return discards the arguments, restoring the pre-call ESP. EAX holds the
 * result and EIP holds return_address. A frame/setup error changes nothing.
 * An execution error leaves the frame and guest state available to inspect.
 * cpu is host state and must be separate from guest RAM.
 */
R86Result r86_call(R86Cpu *cpu, uint8_t *memory, size_t memory_size,
                   const R86Call *call);

/* Same cdecl call at a mapped guest VA. Registers, return and fault addresses
 * retain guest VA values. Operands and the caller's frame use the full map;
 * the caller chooses a stack that does not overlap code or other live data.
 */
R86Result r86_call_mapped(R86Cpu *cpu, R86Memory memory, const R86Call *call);

#endif
