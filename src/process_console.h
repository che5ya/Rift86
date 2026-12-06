#ifndef RIFT86_PROCESS_CONSOLE_H
#define RIFT86_PROCESS_CONSOLE_H
#include "platform_bridge.h"
#include "rift86.h"

/* The runner owns the host console for one emulated process at a time. */
typedef struct {
    uint32_t handlers[32];
    unsigned count;
    int installed, ignore_interrupt;
    R86Result callback_error;
} R86Console;

int r86_console_control(R86Console *c, R86PlatformBridge *platform,
                        uint32_t args_va, uint32_t *argc, uint32_t *value);
int r86_console_poll(R86Console *c);
void r86_console_close(R86Console *c);
#endif
