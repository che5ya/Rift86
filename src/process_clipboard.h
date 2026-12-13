#ifndef RIFT86_PROCESS_CLIPBOARD_H
#define RIFT86_PROCESS_CLIPBOARD_H

#include "process_local.h"
#include "window_bridge.h"

typedef struct {
    R86LocalBridge *local;
    R86WindowBridge *window;
    uint32_t thread, opener, handle;
} R86Clipboard;

int r86_clipboard_dispatch(R86Clipboard *clipboard, const char *name, uint32_t args_va,
                            uint32_t *argc, uint32_t *value);
void r86_clipboard_close(R86Clipboard *clipboard);
#endif
