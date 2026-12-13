#ifndef RIFT86_WINDOW_BRIDGE_H
#define RIFT86_WINDOW_BRIDGE_H

#include "pe32.h"
#include "process_icons.h"
#include "rift86.h"

typedef struct {
    const R86PeImage *image;
    R86Process *process; /* Present for process startup and GUI creation callbacks. */
    struct R86GdiBridge *gdi;
    R86IconBridge *icons; /* System and guest resource handles owned by the process. */
    struct R86WindowObjects *objects;
    struct R86WindowQueue *queue;
    struct R86Menu *menus;
    struct R86WindowBatch *layouts;
    const unsigned *active_workers;
    uint32_t *last_error;
    int (*idle)(void *, uint32_t);
    void *idle_context;
    uint32_t next_atom, next_hwnd, next_menu, next_layout, next_timer, next_dialog;
#ifndef _WIN32
    uint32_t focused_window;
#endif
    int trace;
    R86Result callback_error;
} R86WindowBridge;

void r86_window_bridge_init(R86WindowBridge *bridge, const R86PeImage *image);
void r86_window_bridge_close(R86WindowBridge *bridge);
int r86_window_dispatch(void *context, uint32_t target, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);
int r86_window_named_dispatch(R86WindowBridge *bridge, const char *name, uint32_t args_va,
                              uint32_t *argc, uint32_t *value);
int r86_window_file_dialog(R86WindowBridge *bridge, const char *name, uint32_t args_va,
                           uint32_t *argc, uint32_t *value);
int r86_window_modal(R86WindowBridge *bridge, const char *name, uint32_t args_va,
                    uint32_t *argc, uint32_t *value);

#endif
