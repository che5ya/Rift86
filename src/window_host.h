#ifndef RIFT86_WINDOW_HOST_H
#define RIFT86_WINDOW_HOST_H

#include <stdint.h>

typedef uint32_t (*R86WindowCallback)(void *context, uint32_t message,
                                      uint32_t wparam, uint32_t lparam);
/* Keep every record zero-initialized and at a stable address until it is closed.
 * The guest bridge allocates its own identifiers, distinct from native HWNDs/atoms. */
typedef struct {
    uint16_t atom;
    uintptr_t owner_thread;
    unsigned windows;
    unsigned input_class; /* Recognized scalar message contract, or zero. */
} R86WindowHostClass;

typedef enum {
    R86_CONTROL_NONE, R86_CONTROL_STATUS, R86_CONTROL_TOOLBAR, R86_CONTROL_REBAR,
    R86_CONTROL_LISTVIEW, R86_CONTROL_STATIC, R86_CONTROL_EDIT, R86_CONTROL_TAB
} R86ControlKind;

typedef struct R86WindowHost R86WindowHost;
struct R86WindowHost {
    R86WindowCallback callback;
    void *context, *window;
    R86WindowHostClass *cls;
    R86WindowHost *parent, *first_child, *next_sibling;
    R86WindowHost *next_attached; /* Host-owned TLS list on Windows. */
    uintptr_t default_proc; /* Private native control procedure. */
    uintptr_t class_cursor;
    uint32_t guest_hwnd; /* Identifier used when a native control sends a command. */
    R86ControlKind control;
    int child, accept_input, override_cursor, dispatching;
    int (*input_ready)(void); /* Active guest import frame on the owning thread. */
    uint32_t (*menu_id)(void *context, uintptr_t native); /* Owned popup to guest menu ID. */
};

typedef struct {
    uint32_t ex_style, style, x, y, width, height;
    const uint16_t *title; /* Host-owned, terminated UTF-16, or NULL. */
    R86WindowHost *parent;
    uint32_t child_id;
    R86ControlKind control;
    int message_only;
} R86WindowPlacement;

/* Icons and the cursor are translated resources. A background brush may be
 * a system color index plus one or a native stock brush from the GDI bridge. */
typedef struct {
    uintptr_t icon, small_icon, cursor, background_brush;
} R86WindowDecor;

int r86_window_host_register(R86WindowHostClass *cls, const uint16_t *name, uint32_t style,
                             const R86WindowDecor *decor);
void r86_window_host_control_class(R86WindowHostClass *cls);
int r86_window_host_unregister(R86WindowHostClass *cls);
int r86_window_host_create(R86WindowHost *host, R86WindowHostClass *cls,
                           const R86WindowPlacement *placement, R86WindowCallback callback, void *context);
int r86_window_host_live(const R86WindowHost *host);
/* Return a Win32 error code, or zero after updating the native parent and child list. */
uint32_t r86_window_host_set_parent(R86WindowHost *host, R86WindowHost *parent);
/* Only fixed scalar message forms are eligible. Host-width values are checked
 * before conversion to x86 DWORDs; an accepted request returns the guest LRESULT. */
int r86_window_host_input(R86WindowHost *host, uint32_t message, uintptr_t wp, uintptr_t lp,
                          uint32_t *result);
uint32_t r86_window_host_send(R86WindowHost *host, uint32_t message,
                              uint32_t wparam, uint32_t lparam);
int r86_window_host_control_key(uint32_t message, uintptr_t wparam, uintptr_t lparam);
uint32_t r86_window_host_control_default(R86WindowHost *host, uint32_t message,
                                         uint32_t wparam, uint32_t lparam);
int r86_window_host_destroy(R86WindowHost *host);
void r86_window_host_close(R86WindowHost *host);

#endif
