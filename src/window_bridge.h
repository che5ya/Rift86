#ifndef RIFT86_WINDOW_BRIDGE_H
#define RIFT86_WINDOW_BRIDGE_H

#include "pe32.h"
#include "rift86.h"
#include "window_host.h"

enum { R86_CLASS_NAME_UNITS = 256 };

/* A single caller-owned class and window on the interpreter's current thread. */
typedef struct {
    const R86PeImage *image;
    R86WindowHost host;
    uint16_t name[R86_CLASS_NAME_UNITS + 1];
    uint32_t atom, next_atom;
    uint32_t hwnd, next_hwnd;
    uint32_t wndproc;
    R86Result callback_error; /* First guest callback failure, or R86_RETURNED. */
} R86WindowBridge;

void r86_window_bridge_init(R86WindowBridge *bridge, const R86PeImage *image);
void r86_window_bridge_close(R86WindowBridge *bridge);
int r86_window_dispatch(void *context, uint32_t target, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);

#endif
