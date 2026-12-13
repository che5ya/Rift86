#include "window_host.h"
#include "window_input_policy.h"

#include <stdbool.h>
#include <stddef.h>

static void unlink_parent(R86WindowHost *host)
{
    if (host->parent) {
        R86WindowHost **link = &host->parent->first_child;
        while (*link && *link != host) link = &(*link)->next_sibling;
        if (*link) *link = host->next_sibling;
    }
    host->parent = NULL;
    host->next_sibling = NULL;
}

static void link_parent(R86WindowHost *host, R86WindowHost *parent)
{
    if (!parent) return;
    host->parent = parent;
    host->next_sibling = parent->first_child;
    parent->first_child = host;
}

/* Clear our bookkeeping even if the OS destroys a child with its parent. */
static void detach(R86WindowHost *host)
{
    unlink_parent(host);
    while (host->first_child) {
        R86WindowHost *child = host->first_child;
        host->first_child = child->next_sibling;
        child->parent = NULL;
        child->next_sibling = NULL;
    }
    --host->cls->windows;
    *host = (R86WindowHost){0};
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>

typedef struct {
    R86WindowHost *host;
    UINT message;
    WPARAM wparam;
    LPARAM lparam;
    bool pending;
} NativeSend;

/* Match same-thread guest WM_APP calls separately from external scalar messages. */
static _Thread_local NativeSend *active_send;
static _Thread_local R86WindowHost *attached_windows;

typedef struct {
    BOOL (WINAPI *set)(HWND, SUBCLASSPROC, UINT_PTR, DWORD_PTR);
    BOOL (WINAPI *get)(HWND, SUBCLASSPROC, UINT_PTR, DWORD_PTR *);
    BOOL (WINAPI *remove)(HWND, SUBCLASSPROC, UINT_PTR);
    LRESULT (WINAPI *next)(HWND, UINT, WPARAM, LPARAM);
} NativeSubclass;

static _Thread_local NativeSubclass subclass;

static FARPROC subclass_export(HMODULE comctl, const char *name, WORD ordinal)
{
    FARPROC entry = GetProcAddress(comctl, name);
    return entry ? entry : GetProcAddress(comctl, MAKEINTRESOURCEA(ordinal));
}

static bool load_subclass(void)
{
    if (subclass.set) return true;
    HMODULE comctl = GetModuleHandleW(L"comctl32.dll");
    if (!comctl) return false;
    /* Legacy COMCTL32 exposes the helpers at ordinals 410 through 413.
     * Resolve the complete interface before installing a window callback. */
    NativeSubclass api = {
        (BOOL (WINAPI *)(HWND, SUBCLASSPROC, UINT_PTR, DWORD_PTR))
            subclass_export(comctl, "SetWindowSubclass", 410),
        (BOOL (WINAPI *)(HWND, SUBCLASSPROC, UINT_PTR, DWORD_PTR *))
            subclass_export(comctl, "GetWindowSubclass", 411),
        (BOOL (WINAPI *)(HWND, SUBCLASSPROC, UINT_PTR))
            subclass_export(comctl, "RemoveWindowSubclass", 412),
        (LRESULT (WINAPI *)(HWND, UINT, WPARAM, LPARAM))
            subclass_export(comctl, "DefSubclassProc", 413)
    };
    if (!api.set || !api.get || !api.remove || !api.next) return false;
    subclass = api;
    return true;
}

static uintptr_t current_thread(void) { return GetCurrentThreadId(); }

static LRESULT CALLBACK control_proc(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                     UINT_PTR id, DWORD_PTR data);

static bool owns_window(const R86WindowHost *host)
{
    HWND window = host->window;
    if (GetWindowThreadProcessId(window, NULL) != (DWORD)host->cls->owner_thread) return false;
    if (host->control) {
        DWORD_PTR data;
        return subclass.get(window, control_proc, (UINT_PTR)host, &data) != 0;
    }
    return GetClassLongW(window, GCW_ATOM) == host->cls->atom &&
           GetWindowLongPtrW(window, 0) == (LONG_PTR)host;
}

static R86WindowHost **attached(HWND window)
{
    R86WindowHost **link = &attached_windows;
    while (*link && (*link)->window != window) link = &(*link)->next_attached;
    return link;
}

static void detach_native(R86WindowHost **link)
{
    R86WindowHost *host = *link;
    *link = host->next_attached;
    if (host->control) subclass.remove(host->window, control_proc, (UINT_PTR)host);
    else if (GetWindowLongPtrW(host->window, 0) == (LONG_PTR)host)
        SetWindowLongPtrW(host->window, 0, 0);
    detach(host);
}

static bool apply_client_cursor(const R86WindowHost *host, HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg != WM_SETCURSOR || !host->override_cursor || (HWND)wp != window || LOWORD(lp) != HTCLIENT)
        return false;
    SetCursor((HCURSOR)host->class_cursor);
    return true;
}

static int deliver_input(R86WindowHost *host, uint32_t message, uint32_t wp, uint32_t lp,
                         uint32_t *result);

static int toolbar_command(R86WindowHost *frame, WPARAM wp, LPARAM lp, uint32_t *result)
{
    if (frame->cls->input_class != INPUT_SUMATRA_FRAME || frame->parent ||
        !wp || wp > UINT16_MAX || !lp) return 0;
    R86WindowHost *toolbar = *attached((HWND)lp);
    if (!r86_window_host_live(toolbar) || toolbar->control != R86_CONTROL_TOOLBAR ||
        !toolbar->guest_hwnd || !IsChild(frame->window, toolbar->window)) return 0;
    return deliver_input(frame, WM_COMMAND, (uint32_t)wp, toolbar->guest_hwnd, result);
}

static int init_popup(R86WindowHost *frame, WPARAM wp, LPARAM lp, uint32_t *result)
{
    if (frame->cls->input_class != INPUT_SUMATRA_FRAME || frame->parent || !frame->menu_id ||
        (uintptr_t)lp > UINT16_MAX) return 0;
    uint32_t menu = frame->menu_id(frame->context, (uintptr_t)wp);
    return menu && deliver_input(frame, WM_INITMENUPOPUP, menu, (uint32_t)lp, result);
}

static LRESULT CALLBACK control_proc(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                     UINT_PTR id, DWORD_PTR data)
{
    (void)data;
    R86WindowHost **link = attached(window);
    R86WindowHost *host = *link;
    if (host != (R86WindowHost *)id) return subclass.next(window, message, wp, lp);
    if (message == WM_NCDESTROY) {
        detach_native(link);
    } else if (apply_client_cursor(host, window, message, wp, lp)) {
        return TRUE;
    } else if (host->accept_input && host->input_ready && host->input_ready() &&
               r86_window_host_control_key(message, (uintptr_t)wp, (uintptr_t)lp)) {
        return (LRESULT)(int32_t)host->callback(host->context, message, (uint32_t)wp, (uint32_t)lp);
    }
    return subclass.next(window, message, wp, lp);
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    NativeSend *send = active_send;
    if (send && send->pending && send->host->window == window && send->message == message &&
        send->wparam == wp && send->lparam == lp && InSendMessageEx(NULL) == ISMEX_NOSEND &&
        GetWindowLongPtrW(window, 0) == (LONG_PTR)send->host) {
        send->pending = false;
        return (LRESULT)(int32_t)send->host->callback(send->host->context, message, (uint32_t)wp, (uint32_t)lp);
    }
    R86WindowHost **link = attached(window);
    R86WindowHost *host = *link;
    if (host) {
        if (message == WM_NCDESTROY) {
            detach_native(link);
        } else {
            if (apply_client_cursor(host, window, message, wp, lp)) return TRUE;
            uint32_t value;
            if (message == WM_COMMAND && toolbar_command(host, wp, lp, &value))
                return (LRESULT)(int32_t)value;
            if (message == WM_INITMENUPOPUP && init_popup(host, wp, lp, &value))
                return (LRESULT)(int32_t)value;
            /* The focus peer is a native HWND. The editor treats it as external. */
            uintptr_t field = message == WM_SETFOCUS || message == WM_KILLFOCUS ? 0 : (uintptr_t)wp;
            if (r86_window_host_input(host, message, field, (uintptr_t)lp, &value))
                return (LRESULT)(int32_t)value;
            /* DefWindowProc would destroy an editor/main window even with an
             * invalid WM_CLOSE shape or before its guest WNDPROC is ready. */
            if (message == WM_CLOSE && host->cls->input_class != INPUT_NONE) return 0;
        }
    }
    return DefWindowProcW(window, message, wp, lp);
}

static uint16_t register_class(const uint16_t *name, uint32_t style, const R86WindowDecor *decor)
{
    WNDCLASSEXW cls = {0};
    cls.cbSize = sizeof cls;
    cls.style = style;
    cls.lpfnWndProc = window_proc;
    cls.cbWndExtra = (int)sizeof(LONG_PTR);
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpszClassName = (const WCHAR *)name;
    if (decor) {
        cls.hIcon = (HICON)decor->icon;
        cls.hIconSm = (HICON)decor->small_icon;
        cls.hCursor = (HCURSOR)decor->cursor;
        cls.hbrBackground = (HBRUSH)decor->background_brush;
    }
    return RegisterClassExW(&cls);
}

static void *create_window(R86WindowHost *host, R86WindowHostClass *cls, const R86WindowPlacement *p)
{
    HWND parent = p->message_only ? HWND_MESSAGE : p->parent ? (HWND)p->parent->window : NULL;
    HMENU menu = (HMENU)(uintptr_t)p->child_id;
    static const WCHAR *const classes[] = {
        [R86_CONTROL_STATUS] = STATUSCLASSNAMEW, [R86_CONTROL_TOOLBAR] = TOOLBARCLASSNAMEW,
        [R86_CONTROL_REBAR] = REBARCLASSNAMEW, [R86_CONTROL_LISTVIEW] = WC_LISTVIEWW,
        [R86_CONTROL_STATIC] = L"Static", [R86_CONTROL_EDIT] = L"Edit",
        [R86_CONTROL_TAB] = WC_TABCONTROLW
    };
    if ((unsigned)p->control >= sizeof classes / sizeof classes[0]) return NULL;
    if (p->control && !load_subclass()) {
        fputs("stage=control status=fail reason=COMCTL32-subclass-exports\n", stderr);
        return NULL;
    }
    LPCWSTR name = p->control ? classes[p->control] : MAKEINTRESOURCEW(cls->atom);
    HWND window = CreateWindowExW(p->ex_style, name, (const WCHAR *)p->title,
                                  p->style, (int)p->x, (int)p->y, (int)p->width, (int)p->height,
                                  parent, menu, GetModuleHandleW(NULL), NULL);
    if (!window) return NULL;
    if (p->control) host->default_proc = (uintptr_t)GetWindowLongPtrW(window, GWLP_WNDPROC);
    SetLastError(ERROR_SUCCESS);
    BOOL linked = p->control ? subclass.set(window, control_proc, (UINT_PTR)host, 0)
        : SetWindowLongPtrW(window, 0, (LONG_PTR)host) != 0 || GetLastError() == ERROR_SUCCESS;
    if (!linked) {
        DestroyWindow(window);
        return NULL;
    }
    return window;
}

static uint32_t send_message(R86WindowHost *host, uint32_t message, uint32_t wp, uint32_t lp)
{
    NativeSend call = {host, message, (WPARAM)wp, (LPARAM)(int32_t)lp, true};
    NativeSend *previous = active_send;
    active_send = &call;
    LRESULT result = SendMessageW(host->window, call.message, call.wparam, call.lparam);
    active_send = previous;
    return (uint32_t)result;
}

static int destroy_window(R86WindowHost *host) { return DestroyWindow(host->window) != 0; }
static int unregister_class(R86WindowHostClass *cls)
{
    return UnregisterClassW(MAKEINTRESOURCEW(cls->atom), GetModuleHandleW(NULL)) != 0;
}

#else
/* This backend exercises guest ownership and synchronous delivery on Linux. */
static uintptr_t current_thread(void)
{
    static _Thread_local char identity;
    return (uintptr_t)&identity;
}
static uint16_t register_class(const uint16_t *name, uint32_t style, const R86WindowDecor *decor)
{
    (void)name; (void)style; (void)decor;
    return 1; /* Private live marker; only the bridge issues guest-visible class atoms. */
}
static void *create_window(R86WindowHost *host, R86WindowHostClass *cls, const R86WindowPlacement *p)
{
    (void)cls; (void)p;
    return host;
}
static bool owns_window(const R86WindowHost *host) { return host->window == host; }
static uint32_t send_message(R86WindowHost *host, uint32_t message, uint32_t wp, uint32_t lp)
{
    return host->callback(host->context, message, wp, lp);
}
static int destroy_window(R86WindowHost *host)
{
    R86WindowHost *w = host;
    for (;;) {
        while (w->first_child) w = w->first_child;
        R86WindowHost *parent = w->parent;
        bool complete = w == host;
        detach(w);
        if (complete) return 1;
        w = parent;
    }
}
static int unregister_class(R86WindowHostClass *cls) { (void)cls; return 1; }
#endif

static bool owns_class(const R86WindowHostClass *cls)
{
    return cls && cls->atom && cls->owner_thread == current_thread();
}

int r86_window_host_register(R86WindowHostClass *cls, const uint16_t *name, uint32_t style,
                             const R86WindowDecor *decor)
{
    if (!cls || cls->atom || !name || !name[0]) return 0;
    uint16_t atom = register_class(name, style, decor);
    if (!atom) return 0;
    *cls = (R86WindowHostClass){.atom = atom, .owner_thread = current_thread(), .input_class = input_class(name)};
    return 1;
}

int r86_window_host_live(const R86WindowHost *host)
{
    return host && host->window && owns_class(host->cls) && owns_window(host);
}

uint32_t r86_window_host_set_parent(R86WindowHost *host, R86WindowHost *parent)
{
    if (!r86_window_host_live(host) || (parent && !r86_window_host_live(parent)))
        return 1400; /* ERROR_INVALID_WINDOW_HANDLE */
    for (R86WindowHost *ancestor = parent; ancestor; ancestor = ancestor->parent)
        if (ancestor == host) return 87; /* ERROR_INVALID_PARAMETER */
#ifdef _WIN32
    SetLastError(ERROR_SUCCESS);
    if (!SetParent(host->window, parent ? parent->window : NULL)) {
        DWORD error = GetLastError();
        if (error) return error;
    }
#endif
    unlink_parent(host);
    link_parent(host, parent);
    return 0;
}

void r86_window_host_control_class(R86WindowHostClass *cls)
{
    if (!cls->atom) *cls = (R86WindowHostClass){.atom = 1, .owner_thread = current_thread()};
}

int r86_window_host_create(R86WindowHost *host, R86WindowHostClass *cls,
                           const R86WindowPlacement *p, R86WindowCallback callback, void *context)
{
    if (!host || host->window || !owns_class(cls) || !p || (!p->control && !callback)) return 0;
    if (p->parent && !r86_window_host_live(p->parent)) return 0;
    bool child = (p->style & UINT32_C(0x40000000)) != 0; /* WS_CHILD */
    if ((child && !p->parent) || (!child && (p->child_id || p->control))) return 0;
    void *window = create_window(host, cls, p);
    if (!window) return 0;
    *host = (R86WindowHost){.callback = callback, .context = context, .cls = cls,
                            .child = child, .control = p->control, .window = window,
                            .default_proc = host->default_proc};
    link_parent(host, p->parent);
#ifdef _WIN32
    host->next_attached = attached_windows;
    attached_windows = host;
#endif
    ++cls->windows;
    return 1;
}

static bool editor_owner(R86WindowHost *host)
{
    while (host->child) {
        host = host->parent;
        if (!r86_window_host_live(host) || !host->accept_input) return false;
    }
    return !host->parent && host->cls->input_class == INPUT_NOTEPAD2;
}

static int deliver_input(R86WindowHost *host, uint32_t message, uint32_t wp, uint32_t lp,
                         uint32_t *result)
{
    if (!host->accept_input || !host->input_ready || !host->input_ready()) return 0;
    *result = 0;
    if (!host->dispatching) {
        host->dispatching = 1;
        *result = host->callback(host->context, message, wp, lp);
        host->dispatching = 0;
    }
    return 1;
}

static int viewer_input(R86WindowHost *host, uint32_t message, uintptr_t wp, uintptr_t lp,
                        uint32_t *result)
{
    R86WindowHost *parent = host->parent;
    if (host->cls->input_class == INPUT_SUMATRA_CANVAS) {
        if (!host->child || !r86_window_host_live(parent) || !parent->accept_input ||
            parent->cls->input_class != INPUT_SUMATRA_FRAME || !viewer_canvas_message(message, wp, lp))
            return 0;
    } else if (parent || !viewer_frame_message(message, wp, lp)) return 0;
    return deliver_input(host, message, (uint32_t)wp, (uint32_t)lp, result);
}

int r86_window_host_input(R86WindowHost *host, uint32_t message, uintptr_t wp, uintptr_t lp,
                          uint32_t *result)
{
    if (!result || !r86_window_host_live(host) || !host->accept_input) return 0;
    if (host->cls->input_class == INPUT_SUMATRA_CANVAS || host->cls->input_class == INPUT_SUMATRA_FRAME)
        return viewer_input(host, message, wp, lp, result);
    if (host->cls->input_class == INPUT_SCINTILLA) {
        if (!editor_message(message, wp, lp) || !editor_owner(host)) return 0;
    } else if (host->cls->input_class == INPUT_NOTEPAD2 && !host->parent) {
        if (!main_message(message, wp, lp)) return 0;
    } else return 0;
    *result = 0;
    if (!host->dispatching && host->input_ready && host->input_ready()) {
        host->dispatching = 1;
        *result = host->callback(host->context, message, (uint32_t)wp, (uint32_t)lp);
        host->dispatching = 0;
    }
    return 1;
}

uint32_t r86_window_host_send(R86WindowHost *host, uint32_t message, uint32_t wparam, uint32_t lparam)
{
    if (message < 0x8000 || message > 0xbfff || !r86_window_host_live(host) || host->control) return 0;
    return send_message(host, message, wparam, lparam);
}

int r86_window_host_control_key(uint32_t message, uintptr_t wp, uintptr_t lp)
{
    if (wp > UINT16_MAX || (lp > UINT32_MAX && lp != (uintptr_t)(intptr_t)(int32_t)lp)) return 0;
    switch (message) {
    case 0x100: case 0x101: case 0x102: case 0x104: case 0x105: case 0x106:
        return 1;
    default: return 0;
    }
}

uint32_t r86_window_host_control_default(R86WindowHost *host, uint32_t message,
                                         uint32_t wp, uint32_t lp)
{
    if (!r86_window_host_live(host) || !host->control || !r86_window_host_control_key(message, wp, lp)) return 0;
#ifdef _WIN32
    WNDPROC proc = (WNDPROC)host->default_proc;
    if (proc) return (uint32_t)CallWindowProcW(proc, host->window, message, wp, (LPARAM)(int32_t)lp);
#endif
    return 0;
}

int r86_window_host_destroy(R86WindowHost *host)
{
    return r86_window_host_live(host) && destroy_window(host);
}

int r86_window_host_unregister(R86WindowHostClass *cls)
{
    if (!owns_class(cls) || cls->windows || !unregister_class(cls)) return 0;
    *cls = (R86WindowHostClass){0};
    return 1;
}

void r86_window_host_close(R86WindowHost *host)
{
    if (!host || !host->window || !owns_class(host->cls)) return;
    host->accept_input = 0;
    if (r86_window_host_destroy(host)) return;
#ifdef _WIN32
    /* The bridge is retiring this record. A failed native destruction must
     * not leave the thread registry pointing into the freed bridge. */
    R86WindowHost **link = attached(host->window);
    if (*link == host) detach_native(link);
#endif
}
