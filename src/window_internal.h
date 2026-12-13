#ifndef RIFT86_WINDOW_INTERNAL_H
#define RIFT86_WINDOW_INTERNAL_H
#include "window_bridge.h"
#include "window_host.h"

enum { R86_CLASS_NAME_UNITS = 256, R86_WINDOW_CLASSES = 16, R86_WINDOWS = 64,
       R86_WINDOW_EXTRA = 64, R86_TOOLBAR_BUTTONS = 64 };

typedef struct { uint32_t id; int active; } R86ClassCursor;

typedef struct {
    uint16_t name[R86_CLASS_NAME_UNITS + 1];
    uint16_t menu_name[R86_CLASS_NAME_UNITS + 1];
    R86WindowHostClass host;
    uint32_t atom, wndproc, style, instance, extra, menu_id, icon, cursor, background, small_icon;
    R86ClassCursor cursor_override;
} R86WindowClass;

typedef struct {
    R86WindowHost host;
    R86WindowBridge *bridge;
    R86WindowClass *wc;
    uint32_t hwnd, wndproc, parent, id, style, ex_style, userdata, callback_depth;
#ifndef _WIN32
    int32_t x, y, width, height;
    int visible;
    uint32_t scroll[2][5];
#endif
#ifndef _WIN32
    uint32_t toolbar[R86_TOOLBAR_BUTTONS][5];
    uint16_t *toolbar_labels[R86_TOOLBAR_BUTTONS];
    uint16_t toolbar_widths[R86_TOOLBAR_BUTTONS];
    unsigned buttons, strings, status_parts, rebar_bands;
    int status_simple;
    uint16_t control_title[1024];
    uint32_t control_font, selection_start, selection_end;
    int control_font_set, edit_modified;
    uint32_t extended_style;
    struct R86TabState *tab;
#endif
    uint32_t control_images[3];
    uint32_t menu;
    struct R86Timer *timers;
    int destroying;
    uint8_t extra[R86_WINDOW_EXTRA];
} R86Window;

typedef struct R86WindowObjects {
    R86WindowClass classes[R86_WINDOW_CLASSES];
    R86WindowHostClass control_class;
    R86ClassCursor control_cursors[R86_CONTROL_TAB + 1];
    R86Window windows[R86_WINDOWS];
} R86WindowObjects;

const uint8_t *r86_window_span(const R86PeImage *image, uint32_t va, size_t bytes);
int r86_window_text(R86WindowBridge *b, uint32_t va, uint16_t *out, size_t cap, uint32_t *value);
int r86_window_dup_text(R86WindowBridge *b, uint32_t va, uint16_t **out, uint32_t *value);
int r86_window_class(R86WindowBridge *b, uint32_t id, R86WindowClass **wc, uint32_t *value);
int r86_window_instance(R86WindowBridge *b, const char *name, const uint32_t *a, uint32_t *value);
R86Window *r86_window_lookup(R86WindowBridge *b, uint32_t id);
R86Window *r86_window_find(R86WindowBridge *b, uint32_t id);
uint32_t r86_window_popup_id(void *window, uintptr_t native);
int r86_window_deliver_queued(R86WindowBridge *b, const uint32_t *fields, uint32_t *value);
R86ControlKind r86_window_control_kind(const uint16_t *name);
int r86_window_toolbar(R86Window *w, const uint32_t *a, uint32_t *value);
void r86_window_toolbar_close(R86Window *w);
int r86_window_dialog_item(R86Window *parent, const char *name, const uint32_t *a, uint32_t *value);
int r86_window_read_text(R86Window *w, uint32_t va, uint32_t units, uint32_t *value);
int r86_window_write_text(R86Window *w, uint32_t va, uint32_t *value);
uint32_t r86_window_text_length(R86Window *w);
int r86_window_edit(R86Window *w, const uint32_t *a, uint32_t *value);
int r86_window_tab(R86Window *w, const uint32_t *a, uint32_t *value);
void r86_window_tab_close(R86Window *w);
int r86_window_default(R86Window *w, const uint32_t *a, uint32_t *value);
void r86_window_apply_class_cursor(R86Window *w);
int r86_window_input_dispatch(R86WindowBridge *b, const char *name, uint32_t va,
                               uint32_t *argc, uint32_t *value);
int r86_window_control_message(R86Window *w, const uint32_t *a, uint32_t *value);
typedef struct {
    struct Posted *posts, **tail;
    unsigned count;
} R86PostedQueue;
uint32_t r86_window_post(R86WindowBridge *b, R86PostedQueue *q, const uint32_t *a);
int r86_window_take_post(R86WindowBridge *b, R86PostedQueue *q, const uint32_t *a,
                         int remove, uint32_t *fields);
void r86_window_posts_forget(R86PostedQueue *q, uint32_t hwnd);
void r86_window_queue_close(R86WindowBridge *b);
void r86_window_queue_forget(R86WindowBridge *b, uint32_t hwnd);
uint32_t r86_window_timer(R86WindowBridge *b, const uint32_t *args, int start);
int r86_window_timer_id(R86Window *w, uintptr_t native_id, uint32_t *id);
void r86_window_timers_close(R86Window *w);
int r86_window_queue_dispatch(R86WindowBridge *b, const char *name, uint32_t args_va,
                               uint32_t *argc, uint32_t *value);
int r86_window_geometry(R86WindowBridge *b, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);
int r86_window_position_target(R86Window *w, uint32_t after, uint32_t flags, uintptr_t *target);
uint32_t r86_window_position(R86Window *w, const uint32_t *a);
int r86_window_layout_dispatch(R86WindowBridge *b, const char *name, uint32_t va,
                               uint32_t *argc, uint32_t *value);
void r86_window_layout_close(R86WindowBridge *b);
void r86_window_menu_close(R86WindowBridge *b);
void r86_window_class_menu(R86Window *window);
void r86_window_menu_destroyed(R86WindowBridge *b, uint32_t id);
int r86_window_menu_dispatch(R86WindowBridge *b, const char *name, uint32_t va,
                             uint32_t *argc, uint32_t *value);
#endif
