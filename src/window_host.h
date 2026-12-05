#ifndef RIFT86_WINDOW_HOST_H
#define RIFT86_WINDOW_HOST_H

#include <stdint.h>

typedef uint32_t (*R86WindowCallback)(void *context, uint32_t message,
                                      uint32_t wparam, uint32_t lparam);

/* Zero-initialize in its final location. Register, use and close on the
 * same thread. The guest bridge keeps its own class and window identifiers. */
typedef struct {
    R86WindowCallback callback;
    void *context;
    uintptr_t owner_thread;
    uint16_t class_atom;
    void *window; /* Private host HWND, or a live marker on the test host. */
} R86WindowHost;

int r86_window_host_register(R86WindowHost *host, R86WindowCallback callback, void *context);
int r86_window_host_create(R86WindowHost *host);
uint32_t r86_window_host_send(R86WindowHost *host, uint32_t message,
                              uint32_t wparam, uint32_t lparam);
int r86_window_host_destroy(R86WindowHost *host);
int r86_window_host_unregister(R86WindowHost *host);
void r86_window_host_close(R86WindowHost *host);

#endif
