#include "window_host.h"

#include <stdbool.h>
#include <stddef.h>

static bool private_message(uint32_t message)
{
    return message >= 0x8000 && message <= 0xbfff;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef struct {
    R86WindowHost *host;
    UINT message;
    WPARAM wparam;
    LPARAM lparam;
    bool pending;
} NativeSend;

/* SendMessageW enters a same-thread WNDPROC synchronously. Each nested send
 * installs its own record and restores the interrupted one when it returns. */
static _Thread_local NativeSend *active_send;

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    NativeSend *send = active_send;
    if (send && send->pending && send->host->window == window && send->message == message &&
        send->wparam == wparam && send->lparam == lparam && InSendMessageEx(NULL) == ISMEX_NOSEND) {
        send->pending = false;
        uint32_t result = send->host->callback(send->host->context, message,
                                               (uint32_t)wparam, (uint32_t)lparam);
        return (LRESULT)(int32_t)result;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

static uintptr_t current_thread(void)
{
    return GetCurrentThreadId();
}

static uint16_t register_class(void)
{
    /* The local class belongs to the runner's module. An unrelated class
     * with the same name makes registration fail and is never adopted. */
    static volatile LONG serial;
    DWORD number = (DWORD)InterlockedIncrement(&serial);
    WCHAR name[] = L"Rift86.Hidden.00000000";
    for (unsigned i = 0; i < 8; ++i) {
        name[(sizeof name / sizeof name[0]) - 2 - i] = L"0123456789ABCDEF"[number & 0xf];
        number >>= 4;
    }
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = name;
    wc.cbWndExtra = (int)sizeof(LONG_PTR);
    return RegisterClassW(&wc);
}

static void *create_window(R86WindowHost *host)
{
    HWND window = CreateWindowExW(0, MAKEINTRESOURCEW(host->class_atom), NULL, WS_POPUP,
                                  0, 0, 0, 0, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!window)
        return NULL;
    /* Native creation messages run through DefWindowProcW; no guest data
     * or pointer is attached until CreateWindowExW has succeeded. */
    SetLastError(ERROR_SUCCESS);
    if (!SetWindowLongPtrW(window, 0, (LONG_PTR)host) && GetLastError() != ERROR_SUCCESS) {
        DestroyWindow(window);
        return NULL;
    }
    return window;
}

static bool owns_window(const R86WindowHost *host)
{
    HWND w = host->window;
    return w && GetWindowThreadProcessId(w, NULL) == (DWORD)host->owner_thread &&
           GetClassLongW(w, GCW_ATOM) == host->class_atom &&
           GetWindowLongPtrW(w, 0) == (LONG_PTR)host;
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

static int destroy_window(R86WindowHost *host)
{
    return DestroyWindow(host->window) != 0;
}

static int unregister_class(R86WindowHost *host)
{
    return UnregisterClassW(MAKEINTRESOURCEW(host->class_atom), GetModuleHandleW(NULL)) != 0;
}

#else

static uintptr_t current_thread(void)
{
    static _Thread_local char identity;
    return (uintptr_t)&identity;
}

static uint16_t register_class(void)
{
    return 1;
}

static void *create_window(R86WindowHost *host)
{
    return host;
}

static bool owns_window(const R86WindowHost *host)
{
    return host->window == host;
}

static uint32_t send_message(R86WindowHost *host, uint32_t message, uint32_t wp, uint32_t lp)
{
    return host->callback(host->context, message, wp, lp);
}

static int destroy_window(R86WindowHost *host)
{
    (void)host;
    return 1;
}

static int unregister_class(R86WindowHost *host)
{
    (void)host;
    return 1;
}

#endif

static bool owns_class(const R86WindowHost *host)
{
    return host && host->class_atom && host->owner_thread == current_thread();
}

int r86_window_host_register(R86WindowHost *host, R86WindowCallback callback, void *context)
{
    if (!host || host->class_atom || !callback)
        return 0;
    uint16_t atom = register_class();
    if (!atom)
        return 0;
    *host = (R86WindowHost){.callback = callback, .context = context, .class_atom = atom,
                            .owner_thread = current_thread()};
    return 1;
}

int r86_window_host_create(R86WindowHost *host)
{
    if (!owns_class(host) || owns_window(host))
        return 0;
    host->window = create_window(host);
    return host->window != NULL;
}

uint32_t r86_window_host_send(R86WindowHost *host, uint32_t message,
                              uint32_t wparam, uint32_t lparam)
{
    if (!owns_class(host) || !private_message(message) || !owns_window(host))
        return 0;
    return send_message(host, message, wparam, lparam);
}

int r86_window_host_destroy(R86WindowHost *host)
{
    if (!owns_class(host) || !owns_window(host) || !destroy_window(host))
        return 0;
    host->window = NULL;
    return 1;
}

int r86_window_host_unregister(R86WindowHost *host)
{
    if (!owns_class(host) || owns_window(host) || !unregister_class(host))
        return 0;
    *host = (R86WindowHost){0};
    return 1;
}

void r86_window_host_close(R86WindowHost *host)
{
    if (owns_class(host)) {
        r86_window_host_destroy(host);
        r86_window_host_unregister(host);
    }
}
