#include "window_internal.h"
#include "win86_adapter.h"
#include "pe_bytes.h"

#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { WM_CREATE_GUEST = 1, WM_NCCREATE_GUEST = 0x81, CS32_BYTES = 48 };
#define WS_CHILD_GUEST UINT32_C(0x40000000)
#define WS_VISIBLE_GUEST UINT32_C(0x10000000)
#define CONTROL_PROC_BASE UINT32_C(0x77000000)
#define HWND_MESSAGE_GUEST UINT32_C(0xfffffffd)

static R86Window *unused(R86WindowBridge *b)
{
    for (unsigned i = 0; i < R86_WINDOWS; ++i) {
        R86Window *w = b->objects->windows+i;
        if (!w->callback_depth && !r86_window_host_live(&w->host)) return w;
    }
    return NULL;
}

static uint32_t invoke_proc(R86Window *w, uint32_t proc, uint32_t message, uint32_t wp, uint32_t lp)
{
    R86WindowBridge *b = w->bridge;
    if (b->callback_error.status != R86_RETURNED) return 0;
    uint32_t args[] = {w->hwnd, message, wp, lp};
    ++w->callback_depth;
    R86Win86Outcome result = r86_win86_callback(proc, args);
    --w->callback_depth;
    if (result.result.status == R86_RETURNED) return result.cpu.eax;
    if (b->callback_error.status == R86_RETURNED) b->callback_error = result.result;
    return 0;
}

static uint32_t callback(void *context, uint32_t message, uint32_t wp, uint32_t lp)
{
    R86Window *w = context;
    R86WindowBridge *b = w->bridge;
    uint32_t hwnd = w->hwnd;
    int trace_close = b->trace && message == 0x10; /* WM_CLOSE */
    if (trace_close) fprintf(stderr, "stage=window action=close status=begin hwnd=0x%08x\n", (unsigned)hwnd);
    uint32_t result = invoke_proc(w, w->wndproc, message, wp, lp);
    if (trace_close)
        fprintf(stderr, "stage=window action=close status=%s hwnd=0x%08x\n",
                b->callback_error.status == R86_RETURNED ? "returned" : "fault", (unsigned)hwnd);
    return result;
}

int r86_window_deliver_queued(R86WindowBridge *b, const uint32_t *fields, uint32_t *value)
{
    R86Window *w = r86_window_lookup(b, fields[0]);
    if (w && w->wndproc) *value = callback(w, fields[1], fields[2], fields[3]);
    if (b->callback_error.status == R86_RETURNED) return 1;
    *value = b->callback_error.instruction_address;
    return -1;
}

/* Native creation processes its own CREATESTRUCTW. The x86 WNDPROC sees
 * only this separately marshalled 48-byte representation in guest memory. */
static int create_messages(R86Window *w, const uint32_t *a)
{
    R86Process *p = w->bridge->process;
    if (!p) return 1; /* The legacy callback smoke driver owns lifecycle messages on the host. */
    uint32_t address = r86_process_alloc(p, CS32_BYTES);
    if (!address) return 0;
    uint8_t *cs = r86_process_span(p, address, CS32_BYTES, 1);
    const unsigned field[] = {11,10,9,8,7,6,5,4,3,2,1,0};
    for (unsigned i = 0; i < 12; ++i) r86_put_u32(cs+4*i, a[field[i]]);
    uint32_t accepted = callback(w, WM_NCCREATE_GUEST, 0, address);
    if (accepted && r86_window_host_live(&w->host))
        accepted = callback(w, WM_CREATE_GUEST, 0, address) != UINT32_MAX;
    r86_process_free(p, address);
    return accepted && w->bridge->callback_error.status == R86_RETURNED &&
           r86_window_host_live(&w->host);
}

static int create(R86WindowBridge *b, const uint32_t *a, R86ControlKind kind, uint32_t *value)
{
    if (a[10] != b->image->base || !b->next_hwnd) return 1;
    R86WindowClass *wc = NULL;
    if (!kind && r86_window_class(b, a[1], &wc, value) < 0) return -1;
    if (!kind && !wc && b->process && a[1] > UINT16_MAX) {
        uint16_t name[R86_CLASS_NAME_UNITS + 1];
        int read = r86_window_text(b, a[1], name, sizeof name / sizeof name[0], value);
        if (read != 1) return read < 0 ? -1 : 1;
        kind = r86_window_control_kind(name);
    }
    if (!wc && !kind) return 1;
    if (kind && (a[11] || !(a[3] & WS_CHILD_GUEST))) return 1;
    uint16_t title[1024] = {0};
    if (a[2]) {
        int read = r86_window_text(b, a[2], title, sizeof title/sizeof *title, value);
        if (read < 1) return read < 0 ? -1 : 1;
    }
    int message_only = a[8] == HWND_MESSAGE_GUEST;
    R86Window *parent = message_only ? NULL : r86_window_lookup(b, a[8]);
    if (!parent && ((a[3] & WS_CHILD_GUEST) || (a[8] && !message_only))) return 1;
    if (a[9] && !(a[3] & WS_CHILD_GUEST)) return 1; /* Native guest menus require their own handle mapping. */
    R86Window *w = unused(b);
    if (!w) return 1;
    r86_window_timers_close(w);
    r86_window_toolbar_close(w);
    r86_window_tab_close(w);
    *w = (R86Window){.bridge=b, .wc=wc, .wndproc=wc ? wc->wndproc : 0, .hwnd=b->next_hwnd++,
                     .parent=parent ? parent->hwnd : 0, .id=a[9], .style=a[3], .ex_style=a[0]};
#ifndef _WIN32
    w->x = (int32_t)a[4];
    w->y = (int32_t)a[5];
    w->width = (int32_t)a[6];
    w->height = (int32_t)a[7];
    w->visible = (a[3] & WS_VISIBLE_GUEST) != 0;
    memcpy(w->control_title, title, sizeof title);
#endif
    R86WindowPlacement place = {.ex_style=a[0], .style=a[3], .x=a[4], .y=a[5],
        .width=a[6], .height=a[7], .title=a[2] ? title : NULL,
        .parent=parent ? &parent->host : NULL, .child_id=a[9], .control=kind, .message_only=message_only};
    R86WindowHostClass *host_class = wc ? &wc->host : &b->objects->control_class;
    if (kind) r86_window_host_control_class(host_class);
    if (!r86_window_host_create(&w->host, host_class, &place, callback, w)) return 1;
    w->host.guest_hwnd = w->hwnd;
    r86_window_apply_class_cursor(w);
    if (kind) { w->host.input_ready = r86_win86_callback_ready; *value = w->hwnd; return 1; }
    r86_window_class_menu(w);
    if (create_messages(w, a)) {
        w->host.input_ready = r86_win86_callback_ready;
        w->host.menu_id = r86_window_popup_id;
        w->host.accept_input = b->process != NULL;
        *value = w->hwnd;
    } else {
        r86_window_host_close(&w->host);
        r86_window_menu_destroyed(b, w->menu);
    }
    return 1;
}

/* Win32 notifies the parent of WM_DESTROY while its children still exist.
 * Deliver the matching NC notification after child windows have closed. The
 * underlying host owns its own message data and native destruction. */
static int destroy(R86Window *w)
{
    if (!w->bridge->process || w->host.control) {
        int removed = r86_window_host_destroy(&w->host);
        if (removed) { r86_window_toolbar_close(w); r86_window_tab_close(w); }
        return removed;
    }
    if (w->destroying) return 0;
    w->destroying = 1;
    w->host.accept_input = 0;
    callback(w, 2, 0, 0); /* WM_DESTROY */
    for (unsigned i = 0; i < R86_WINDOWS; ++i) {
        R86Window *child = w->bridge->objects->windows+i;
        if (child->parent == w->hwnd && r86_window_host_live(&child->host)) destroy(child);
    }
    callback(w, 0x82, 0, 0); /* WM_NCDESTROY */
    if (!r86_window_host_destroy(&w->host)) return 0;
    r86_window_timers_close(w);
    r86_window_queue_forget(w->bridge, w->hwnd);
    r86_window_menu_destroyed(w->bridge, w->menu);
    w->menu = 0;
    return 1;
}

static uint32_t control_proc(const R86Window *w)
{
    return CONTROL_PROC_BASE + (uint32_t)w->host.control;
}

static int guest_proc(const R86Window *w, uint32_t proc)
{
    const R86PeImage *image = w->bridge->image;
    uint32_t code = image->base + image->code_rva;
    return proc >= code && proc - code < image->code_size;
}

static int window_proc_long(R86Window *w, uint32_t proc, int set, uint32_t *value)
{
    *value = w->wndproc ? w->wndproc : control_proc(w);
    if (set) {
        if (w->host.control && proc == control_proc(w)) proc = 0;
        else if (!guest_proc(w, proc)) { *value = proc; return -1; }
        w->wndproc = proc;
        if (w->host.control) w->host.accept_input = proc != 0;
    }
    return 1;
}

static int call_window_proc(R86WindowBridge *b, const uint32_t *a, uint32_t *value)
{
    R86Window *w = r86_window_lookup(b, a[1]);
    if (!w) return 1;
    if (w->host.control && a[0] == control_proc(w)) {
        if (r86_window_host_control_key(a[2], a[3], a[4])) {
            *value = r86_window_host_control_default(&w->host, a[2], a[3], a[4]);
            return 1;
        }
        return r86_window_control_message(w, a + 1, value);
    }
    if (!guest_proc(w, a[0])) { *value = a[0]; return -1; }
    *value = invoke_proc(w, a[0], a[2], a[3], a[4]);
    if (b->callback_error.status == R86_RETURNED) return 1;
    *value = b->callback_error.instruction_address;
    return -1;
}

static uint32_t window_style(R86Window *w, const uint32_t *a, int set)
{
    int normal = (int32_t)a[1] == -16;
    uint32_t *saved = normal ? &w->style : &w->ex_style;
#ifdef _WIN32
    int index = normal ? GWL_STYLE : GWL_EXSTYLE;
    uint32_t previous = (uint32_t)GetWindowLongW(w->host.window, index);
#else
    uint32_t previous = *saved;
    if (normal) previous = (previous & ~WS_VISIBLE_GUEST) | (w->visible ? WS_VISIBLE_GUEST : 0);
#endif
    if (!set) return previous;
    if (normal && ((a[2] ^ previous) & WS_CHILD_GUEST)) return 0;
#ifdef _WIN32
    SetLastError(ERROR_SUCCESS);
    previous = (uint32_t)SetWindowLongW(w->host.window, index, (LONG)a[2]);
    if (!previous && GetLastError() != ERROR_SUCCESS) return 0;
    *saved = (uint32_t)GetWindowLongW(w->host.window, index);
#else
    *saved = a[2];
    if (normal) w->visible = (a[2] & WS_VISIBLE_GUEST) != 0;
#endif
    return previous;
}

static int window_long(R86Window *w, const uint32_t *a, int set, uint32_t *value)
{
    uint32_t index = a[1];
    if (w->wc && index < w->wc->extra && w->wc->extra-index >= 4) {
        *value = pe_u32(w->extra+index);
        if (set) r86_put_u32(w->extra+index, a[2]);
        return 1;
    }
    switch ((int32_t)index) {
    case -21: *value = w->userdata; if (set) w->userdata = a[2]; return 1;
    case -4: return window_proc_long(w, set ? a[2] : 0, set, value);
    case -6: *value = w->bridge->image->base; break;
    case -8: *value = w->parent; break;
    case -12: *value = w->id; break;
    case -16:
    case -20: *value = window_style(w, a, set); return 1;
    default: return 1;
    }
    return !set; /* Report an unsupported operation when a setter needs more host translation. */
}

static int set_parent(R86WindowBridge *b, const uint32_t *a, uint32_t *value)
{
    R86Window *window = r86_window_lookup(b, a[0]);
    R86Window *parent = r86_window_lookup(b, a[1]);
    uint32_t error = !window || (a[1] && !parent) ? 1400 /* ERROR_INVALID_WINDOW_HANDLE */
        : r86_window_host_set_parent(&window->host, parent ? &parent->host : NULL);
    if (error) {
        if (b->last_error) *b->last_error = error;
        return 1;
    }
    *value = window->parent;
    window->parent = a[1];
    return 1;
}

int r86_window_instance(R86WindowBridge *b, const char *name, const uint32_t *a, uint32_t *value)
{
    if (!strcmp(name, "CallWindowProcW")) return call_window_proc(b, a, value);
    if (!strcmp(name, "SetParent")) return set_parent(b, a, value);
    if (!strcmp(name, "CreateWindowExW")) {
        int handled = create(b, a, R86_CONTROL_NONE, value);
        if (b->callback_error.status == R86_RETURNED) return handled;
    } else if (!strcmp(name, "CreateStatusWindowW")) {
        uint32_t frame[12] = {0,0,a[1],a[0] | WS_CHILD_GUEST,0,0,0,0,a[2],a[3],b->image->base,0};
        return b->process ? create(b, frame, R86_CONTROL_STATUS, value) : 0;
    } else {
        R86Window *w = r86_window_lookup(b, a[0]);
        if (!w) return 1;
        if (!strcmp(name, "DragAcceptFiles")) return 1; /* File-drop delivery needs its own HDROP bridge. */
        if (!strcmp(name, "GetDlgItem") || !strcmp(name, "SetDlgItemTextW") ||
            !strcmp(name, "SetDlgItemInt") || !strcmp(name, "GetDlgItemTextW"))
            return r86_window_dialog_item(w, name, a, value);
        if (!strcmp(name, "GetDlgCtrlID")) { *value = w->id; return 1; }
        if (!strcmp(name, "GetParent")) {
            if (w->style & (WS_CHILD_GUEST | UINT32_C(0x80000000))) *value = w->parent;
            return 1;
        }
        if (!strcmp(name, "IsWindow") || !strcmp(name, "IsWindowUnicode")) { *value = 1; return 1; }
        if (!strcmp(name, "IsChild")) {
            R86Window *child = r86_window_lookup(b, a[1]);
            while (child && (child->style & WS_CHILD_GUEST)) {
                if (child->parent == w->hwnd) { *value = 1; break; }
                child = r86_window_lookup(b, child->parent);
            }
            return 1;
        }
        if (!strcmp(name, "GetWindowLongW") || !strcmp(name, "SetWindowLongW"))
            return window_long(w, a, name[0] == 'S', value);
        if (!strcmp(name, "DefWindowProcW")) {
            if (a[1] == 0x10) { destroy(w); return 1; } /* WM_CLOSE */
            return r86_window_default(w, a, value);
        }
        if (!strcmp(name, "DestroyWindow")) {
            *value = destroy(w) != 0;
        } else if (w->host.control && r86_window_host_control_key(a[1], a[2], a[3])) {
            *value = w->wndproc ? callback(w, a[1], a[2], a[3])
                               : r86_window_host_control_default(&w->host, a[1], a[2], a[3]);
        } else if (w->host.control) {
            return r86_window_control_message(w, a, value);
        } else if (a[1] >= 0x8000 && a[1] <= 0xbfff)
            *value = r86_window_host_send(&w->host, a[1], a[2], a[3]);
        else if (b->process)
            *value = callback(w, a[1], a[2], a[3]); /* Owned guest-to-guest message; VAs stay in guest RAM. */
        if (b->callback_error.status == R86_RETURNED) return 1;
    }
    *value = b->callback_error.instruction_address;
    return -1;
}
