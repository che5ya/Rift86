#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "process_console.h"
#include "pe_bytes.h"
#include "win86_adapter.h"

#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static volatile LONG pending;
static BOOL WINAPI control(DWORD event)
{
    if (event > CTRL_BREAK_EVENT) return FALSE;
    InterlockedOr(&pending, 1L << event);
    return TRUE;
}
static int install(void) { return SetConsoleCtrlHandler(control, TRUE) != 0; }
static void uninstall(void) { SetConsoleCtrlHandler(control, FALSE); }
static unsigned take_events(void) { return (unsigned)InterlockedExchange(&pending, 0); }
#else
#include <signal.h>
static volatile sig_atomic_t pending;
static struct sigaction original;
static void control(int sig) { (void)sig; pending = 1; }
static int install(void)
{
    struct sigaction action = {0};
    action.sa_handler = control;
    sigemptyset(&action.sa_mask);
    return sigaction(SIGINT, &action, &original) == 0;
}
static void uninstall(void) { sigaction(SIGINT, &original, NULL); }
static unsigned take_events(void)
{
    sigset_t set, saved;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigprocmask(SIG_BLOCK, &set, &saved);
    unsigned events = (unsigned)pending;
    pending = 0;
    sigprocmask(SIG_SETMASK, &saved, NULL);
    return events;
}
#endif

void r86_console_close(R86Console *c)
{
    if (c->installed) {
        uninstall();
        take_events();
        c->installed = 0;
    }
}

int r86_console_control(R86Console *c, R86PlatformBridge *platform,
                        uint32_t args_va, uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = r86_process_span(platform->process, args_va, 8, 0);
    if (*argc < 2 || !args) { *value = args_va; return -1; }
    *argc = 2;
    uint32_t proc = pe_u32(args), add = pe_u32(args + 4);
    if (proc && (proc < platform->image->base + platform->image->code_rva ||
                 proc - (platform->image->base + platform->image->code_rva) >= platform->image->code_size)) {
        *value = proc;
        return -1;
    }
    if (!c->installed && (proc || add)) {
        if (!install()) { *value = 0; platform->last_error = 6; return 1; }
        c->installed = 1;
    }
    *value = 1;
    if (!proc) c->ignore_interrupt = add != 0;
    else if (add) {
        if (c->count == sizeof c->handlers / sizeof *c->handlers) {
            *value = 0; platform->last_error = 8;
        } else c->handlers[c->count++] = proc;
    } else {
        unsigned i = c->count;
        while (i && c->handlers[i - 1] != proc) --i;
        if (i) {
            --c->count;
            memmove(c->handlers + i - 1, c->handlers + i, (c->count + 1 - i) * sizeof proc);
        } else { *value = 0; platform->last_error = 87; }
    }
    if (!c->count && !c->ignore_interrupt) r86_console_close(c);
    return 1;
}

/* Run guest code on its executing thread at import boundaries. A Windows console
 * control thread or a POSIX signal handler must never re-enter the interpreter. */
int r86_console_poll(R86Console *c)
{
    if (!c->installed) return 1;
    unsigned events = take_events();
    for (unsigned event = 0; events; events >>= 1, ++event) {
        if (!(events & 1) || (!event && c->ignore_interrupt)) continue;
        uint32_t handlers[32];
        unsigned n = c->count;
        memcpy(handlers, c->handlers, n * sizeof *handlers);
        while (n) {
            R86Win86Outcome out = r86_win86_stdcall_callback(handlers[--n], event);
            if (out.result.status != R86_RETURNED) {
                c->callback_error = out.result;
                return 0;
            }
            if (out.cpu.eax) break;
            if (!n) r86_win86_exit(UINT32_C(0xc000013a));
        }
        if (!c->count) r86_win86_exit(UINT32_C(0xc000013a));
    }
    return 1;
}
