#ifndef RIFT86_WIN86_ADAPTER_H
#define RIFT86_WIN86_ADAPTER_H

#include "rift86.h"
#include "x86emul.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    R86Result result;
    R86Cpu cpu;
} R86Win86Outcome;

/* Bind caller-owned guest RAM on this thread. The image starts at base,
 * followed by stack space for at least nine DWORDs. The top of the stack is
 * the end of the buffer rounded down to a DWORD address. The exclusive end
 * must fit in a DWORD. A rejected bind leaves the previous binding intact.
 * Unbind before releasing or reusing the RAM.
 */
EMU_EXPORT int r86_win86_bind(uint32_t base, uint8_t *bytes, size_t size, size_t image_size);

typedef struct {
    uint32_t rva;
    uint32_t size;
} R86CodeRange;

/* Fetch instructions only in [code.rva, code.rva + code.size). The stack
 * starts at stack_rva; the preceding bytes may include a nonexecutable heap
 * after the PE image. r86_win86_bind permits the entire image as code.
 */
EMU_EXPORT int r86_win86_bind_section(uint32_t base, uint8_t *bytes, size_t size,
                                      size_t stack_rva, R86CodeRange code);
/* Select a separate stack already reserved in the bound guest map. */
EMU_EXPORT int r86_win86_set_stack(uint32_t low, uint32_t high);
/* Bind a caller-reserved, DWORD-aligned NT_TIB (R86_NT_TIB_SIZE bytes) in
 * non-code, non-stack guest RAM. Sets ExceptionList, stack bounds and Self.
 * A successful rebind of the guest image clears the FS segment binding. */
EMU_EXPORT int r86_win86_set_tib(uint32_t guest_va);
/* Bind the x86 TEB prefix through FS:[0x2c], the static TLS vector. */
enum { R86_TEB_TLS_OFFSET = 0x2c, R86_TEB_TLS_SIZE = R86_TEB_TLS_OFFSET + 4 };
EMU_EXPORT int r86_win86_set_teb_tls(uint32_t guest_va, uint32_t tls_vector);
/* Run a top-level stdcall TLS initializer (module, DLL_PROCESS_ATTACH, NULL). */
EMU_EXPORT R86Win86Outcome r86_win86_tls_attach(uint32_t proc, uint32_t module);
EMU_EXPORT R86Win86Outcome r86_win86_tls_notify(uint32_t proc, uint32_t module, uint32_t reason);
EMU_EXPORT R86Win86Outcome r86_win86_thread_start(uint32_t proc, uint32_t arg);

/* The entry and nested callbacks share this instruction budget (default 65536). */
EMU_EXPORT void r86_win86_set_step_limit(uint32_t limit);
/* Install the import dispatcher on this thread after binding. A successful
 * rebind or an unbind clears it. A NULL handler disables imports. */
EMU_EXPORT void r86_win86_set_imports(R86ImportHandler handler, void *context);
/* Called between instructions with no native bridge frame active. */
EMU_EXPORT void r86_win86_set_checkpoint(void (*checkpoint)(void *));
/* Install the x86 check hook at a validated guest pointer slot. The target
 * predicate admits only issued import tokens and uses the import context. */
EMU_EXPORT int r86_win86_set_guard(uint32_t slot, int (*allows_import)(void *, uint32_t));
EMU_EXPORT void r86_win86_unbind(void);

/* During a synchronous host import, run a guest stdcall window procedure
 * with (hwnd, message, wParam, lParam). Inspect result.status even when EAX
 * is zero. This call returns its own result and leaves r86_win86_last alone.
 * A callback must finish with RET 16. Callbacks share the entry instruction
 * budget and guest RAM, with at most eight callbacks nested on one thread.
 */
EMU_EXPORT R86Win86Outcome r86_win86_callback(uint32_t proc, const uint32_t args[4]);
/* Nonzero only while a live import frame can accept a synchronous callback. */
EMU_EXPORT int r86_win86_callback_ready(void);
/* Read ECX from the current guest import frame, or zero outside a frame. */
EMU_EXPORT uint32_t r86_win86_import_ecx(void);
/* Provide the high half of a 64-bit integer result for the current import. */
EMU_EXPORT void r86_win86_set_import_edx(uint32_t value);

/* CRT initializer callback and process termination from a guest import. */
EMU_EXPORT R86Win86Outcome r86_win86_cdecl_callback(uint32_t proc);
/* cdecl callback with explicit DWORD arguments. Its guest caller owns cleanup. */
EMU_EXPORT R86Win86Outcome r86_win86_cdecl_callback_args(uint32_t proc, const uint32_t *args, size_t count);
/* One-argument stdcall callback, including console control handlers. */
EMU_EXPORT R86Win86Outcome r86_win86_stdcall_callback(uint32_t proc, uint32_t arg);
EMU_EXPORT void r86_win86_exit(uint32_t value);

/* EmuExecute returns EAX on success and zero on failure. Read the result
 * after the call on the same thread to distinguish an error from EAX == 0.
 * EIP, ESP and diagnostic addresses are guest virtual addresses.
 */
EMU_EXPORT R86Win86Outcome r86_win86_last(void);

#ifdef __cplusplus
}
#endif
#endif
