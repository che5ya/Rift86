#ifndef RIFT86_WINDOW_MODAL_INTERNAL_H
#define RIFT86_WINDOW_MODAL_INTERNAL_H

#include "window_internal.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef struct {
    HWND native;
    uint32_t guest, userdata;
} R86ModalHandle;

typedef struct R86Modal {
    struct R86Modal *previous;
    R86WindowBridge *bridge;
    R86Window *owner;
    HWND root;
    uint32_t proc, init;
    R86ModalHandle handles[64];
    unsigned count;
} R86Modal;

uint32_t r86_modal_handle(R86Modal *dialog, HWND window);
R86ModalHandle *r86_modal_find(R86Modal *dialog, uint32_t handle);
int r86_modal_items(R86Modal *dialog, const char *name, uint32_t va, uint32_t *argc, uint32_t *value);
#endif
#endif
