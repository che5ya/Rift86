/* Translate Unicode text through guest-owned moveable global memory. */
#include "process_clipboard.h"
#include "window_internal.h"
#include "pe_bytes.h"

#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { UNICODE_TEXT = 13, TEXT_LIMIT = 4 * 1024 * 1024 };
typedef enum { OPEN, CLOSE, EMPTY, COUNT, AVAILABLE, GET, SET } Operation;
static const struct { const char *name; unsigned words; } apis[] = {
    [OPEN] = {"OpenClipboard", 1}, [CLOSE] = {"CloseClipboard", 0},
    [EMPTY] = {"EmptyClipboard", 0}, [COUNT] = {"CountClipboardFormats", 0},
    [AVAILABLE] = {"IsClipboardFormatAvailable", 1}, [GET] = {"GetClipboardData", 1},
    [SET] = {"SetClipboardData", 2}
};

static uint32_t failure(R86Clipboard *clip, uint32_t error)
{
    clip->local->platform->last_error = error;
    return 0;
}

static int owns_session(const R86Clipboard *clip)
{
    return clip->thread && clip->thread == clip->local->platform->thread_id;
}

static void release_handle(R86Clipboard *clip)
{
    r86_local_clipboard_release(clip->local, clip->handle);
    clip->handle = 0;
}

static uint32_t open_clipboard(R86Clipboard *clip, uint32_t hwnd)
{
    R86Window *window = hwnd ? r86_window_lookup(clip->window, hwnd) : NULL;
    if (hwnd && !window) return failure(clip, 1400); /* ERROR_INVALID_WINDOW_HANDLE */
    if (clip->thread) return failure(clip, 5); /* ERROR_ACCESS_DENIED */
#ifdef _WIN32
    if (!OpenClipboard(window ? (HWND)window->host.window : NULL))
        return failure(clip, GetLastError());
#endif
    clip->thread = clip->local->platform->thread_id;
    clip->opener = hwnd;
    return 1;
}

static uint32_t close_clipboard(R86Clipboard *clip)
{
#ifdef _WIN32
    if (!CloseClipboard()) return failure(clip, GetLastError());
    release_handle(clip);
#endif
    clip->thread = 0;
    clip->opener = 0;
    return 1;
}

void r86_clipboard_close(R86Clipboard *clip)
{
    if (owns_session(clip)) close_clipboard(clip);
    release_handle(clip);
}

static uint32_t text_bytes(const void *text, size_t bytes)
{
    if (!text) return 0;
    if (bytes > TEXT_LIMIT) bytes = TEXT_LIMIT;
    const uint8_t *units = text;
    for (uint32_t i = 0; i + 1 < bytes; i += 2)
        if (!pe_u16(units + i)) return i + 2;
    return 0;
}

static uint32_t available(const R86Clipboard *clip)
{
#ifdef _WIN32
    (void)clip;
    return IsClipboardFormatAvailable(CF_UNICODETEXT) != 0;
#else
    return clip->handle != 0;
#endif
}

static uint32_t get_text(R86Clipboard *clip)
{
#ifdef _WIN32
    if (!clip->handle) {
        HGLOBAL host = GetClipboardData(CF_UNICODETEXT);
        if (!host) return failure(clip, GetLastError());
        const void *text = GlobalLock(host);
        if (!text) return failure(clip, GetLastError());
        uint32_t bytes = text_bytes(text, GlobalSize(host));
        if (bytes) clip->handle = r86_local_clipboard_copy(clip->local, text, bytes);
        GlobalUnlock(host);
        if (!bytes) return failure(clip, 13); /* ERROR_INVALID_DATA */
    }
#endif
    return clip->handle;
}

static uint32_t set_text(R86Clipboard *clip, uint32_t handle)
{
    if (!clip->opener) return failure(clip, 5);
    uint32_t capacity = 0;
    const uint8_t *text = r86_local_clipboard_span(clip->local, handle, &capacity);
    uint32_t bytes = text_bytes(text, capacity);
    if (!bytes) return failure(clip, text ? 13 : 6); /* ERROR_INVALID_DATA or ERROR_INVALID_HANDLE */
#ifdef _WIN32
    HGLOBAL host = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!host) return failure(clip, GetLastError());
    void *output = GlobalLock(host);
    if (output) {
        memcpy(output, text, bytes);
        GlobalUnlock(host);
        if (SetClipboardData(CF_UNICODETEXT, host)) host = NULL;
    }
    if (host) {
        uint32_t error = GetLastError();
        GlobalFree(host);
        return failure(clip, error);
    }
#endif
    if (clip->handle != handle) release_handle(clip);
    r86_local_clipboard_adopt(clip->local, handle);
    return clip->handle = handle;
}

static uint32_t session_call(R86Clipboard *clip, Operation op, uint32_t format, uint32_t handle)
{
    if (!owns_session(clip)) return failure(clip, 1418); /* ERROR_CLIPBOARD_NOT_OPEN */
    if (op == CLOSE) return close_clipboard(clip);
    if (op == EMPTY) {
#ifdef _WIN32
        if (!EmptyClipboard()) return failure(clip, GetLastError());
#endif
        release_handle(clip);
        return 1;
    }
    if (format != UNICODE_TEXT) return failure(clip, 87); /* ERROR_INVALID_PARAMETER */
    return op == GET ? get_text(clip) : set_text(clip, handle);
}

int r86_clipboard_dispatch(R86Clipboard *clip, const char *name, uint32_t va,
                            uint32_t *argc, uint32_t *value)
{
    unsigned op = 0;
    while (op < sizeof apis / sizeof apis[0] && strcmp(name, apis[op].name)) ++op;
    if (op == sizeof apis / sizeof apis[0]) return 0;
    unsigned words = apis[op].words;
    const uint8_t *args = words ? r86_process_span(clip->local->platform->process, va, words * 4, 0) : NULL;
    if (*argc < words || (words && !args)) { *value = va; return -1; }
    *argc = words;
    uint32_t first = words ? pe_u32(args) : 0;
    switch (op) {
    case OPEN: *value = open_clipboard(clip, first); break;
    case COUNT: *value = available(clip); break;
    case AVAILABLE: *value = first == UNICODE_TEXT && available(clip); break;
    default: *value = session_call(clip, op, first, words == 2 ? pe_u32(args + 4) : 0); break;
    }
    return 1;
}
