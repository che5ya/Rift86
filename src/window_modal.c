/* Use the native modal loop with a separately marshalled x86 dialog procedure. */
#include "window_modal_internal.h"
#include "window_dialog_template.h"
#include "pe_resources.h"
#include "pe_bytes.h"
#include "win86_adapter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
static _Thread_local R86Modal *active_dialog;

R86ModalHandle *r86_modal_find(R86Modal *dialog, uint32_t handle)
{
    for (unsigned i = 0; i < dialog->count; ++i)
        if (dialog->handles[i].guest == handle && IsWindow(dialog->handles[i].native))
            return dialog->handles + i;
    return NULL;
}

uint32_t r86_modal_handle(R86Modal *dialog, HWND window)
{
    if (!window) return 0;
    if (dialog->owner && window == dialog->owner->host.window) return dialog->owner->hwnd;
    if (window != dialog->root && !IsChild(dialog->root, window)) return 0;
    for (unsigned i = 0; i < dialog->count; ++i)
        if (dialog->handles[i].native == window) return dialog->handles[i].guest;
    if (dialog->count == sizeof dialog->handles / sizeof dialog->handles[0]) return 0;
    R86WindowBridge *b = dialog->bridge;
    if (!b->next_dialog) b->next_dialog = UINT32_C(0x73000000);
    if (b->next_dialog >= UINT32_C(0x74000000)) return 0;
    uint32_t handle = b->next_dialog++;
    dialog->handles[dialog->count++] = (R86ModalHandle){.native=window, .guest=handle};
    return handle;
}

static INT_PTR CALLBACK dialog_proc(HWND window, UINT message, WPARAM w, LPARAM l)
{
    R86Modal *dialog = active_dialog;
    if (message == WM_INITDIALOG) {
        dialog->root = window;
    } else if (window != dialog->root || (message != WM_COMMAND && message != WM_CLOSE)) {
        return FALSE;
    }
    if ((WPARAM)(uint32_t)w != w && message != WM_INITDIALOG) return FALSE;
    uint32_t first = message == WM_INITDIALOG ? r86_modal_handle(dialog, (HWND)w) : (uint32_t)w;
    uint32_t second = message == WM_INITDIALOG ? dialog->init : r86_modal_handle(dialog, (HWND)l);
    uint32_t args[] = {r86_modal_handle(dialog, window), message, first, second};
    R86WindowBridge *b = dialog->bridge;
    R86Win86Outcome result = r86_win86_callback(dialog->proc, args);
    if (b->trace && message == WM_INITDIALOG)
        fprintf(stderr, "stage=dialog action=init status=%d result=0x%08x\n",
                result.result.status, result.cpu.eax);
    if (result.result.status == R86_RETURNED && b->callback_error.status == R86_RETURNED)
        return (INT_PTR)(int32_t)result.cpu.eax;
    if (b->callback_error.status == R86_RETURNED) b->callback_error = result.result;
    EndDialog(window, -1);
    return TRUE;
}

static int open_modal(R86Modal *dialog, const uint8_t *data, uint32_t size, uint32_t *value)
{
    void *copy = malloc(size);
    if (!copy) {
        *dialog->bridge->last_error = ERROR_NOT_ENOUGH_MEMORY;
        return 1;
    }
    memcpy(copy, data, size);
    dialog->previous = active_dialog;
    active_dialog = dialog;
    HWND owner = dialog->owner ? dialog->owner->host.window : NULL;
    SetLastError(0);
    *value = (uint32_t)DialogBoxIndirectParamW(GetModuleHandleW(NULL), copy, owner, dialog_proc, 0);
    DWORD error = GetLastError();
    active_dialog = dialog->previous;
    free(copy);
    if (dialog->bridge->callback_error.status != R86_RETURNED) {
        *value = dialog->bridge->callback_error.instruction_address;
        return -1;
    }
    if (*value == UINT32_MAX) *dialog->bridge->last_error = error;
    return 1;
}
#endif

static int dialog_box(R86WindowBridge *b, const uint8_t *a, uint32_t *value)
{
    const R86PeImage *image = b->image;
    uint32_t module = pe_u32(a), id = pe_u32(a + 4), parent = pe_u32(a + 8), proc = pe_u32(a + 12);
    uint32_t code = image->base + image->code_rva;
    *value = UINT32_MAX;
    if (proc < code || proc - code >= image->code_size) { *value = proc; return -1; }
    R86Window *owner = parent ? r86_window_lookup(b, parent) : NULL;
    if ((module && module != image->base) || (parent && !owner) || !id || id > UINT16_MAX) {
        *b->last_error = 87;
        return 1;
    }
    R86PeResource resource;
    uint32_t error = r86_pe_resource(image, 5, (uint16_t)id, 0, &resource);
    if (error) {
        if (b->trace) fprintf(stderr, "stage=dialog status=missing id=%u error=%u\n", id, error);
        *b->last_error = error;
        return 1;
    }
    const uint8_t *data = image->bytes + resource.data_rva;
    if (!r86_dialog_template_valid(data, resource.size)) {
        if (b->trace) fprintf(stderr, "stage=dialog status=invalid id=%u bytes=%u\n", id, resource.size);
        *b->last_error = 13;
        return 1;
    }
#ifdef _WIN32
    R86Modal dialog = {.bridge=b, .owner=owner, .proc=proc, .init=pe_u32(a + 16)};
    if (b->trace) fprintf(stderr, "stage=dialog status=begin id=%u bytes=%u\n", id, resource.size);
    int status = open_modal(&dialog, data, resource.size, value);
    if (b->trace) fprintf(stderr, "stage=dialog status=end id=%u result=0x%08x error=%u\n",
                          id, *value, status == 1 && *value == UINT32_MAX ? *b->last_error : 0);
    return status;
#else
    *value = 2; /* On a headless host the user cancels. */
    return 1;
#endif
}

static int message_box(R86WindowBridge *b, const uint8_t *a, unsigned words, uint32_t *value)
{
    uint32_t parent = pe_u32(a), type = pe_u32(a + 12);
    R86Window *owner = parent ? r86_window_lookup(b, parent) : NULL;
    *value = 0;
    /* Standard buttons, icon, default button, foreground and text alignment. */
    if ((parent && !owner) || (type & ~UINT32_C(0x001d03ff)) || (type & 15) > 6) {
        *b->last_error = 87;
        return 1;
    }
    uint16_t text[2048] = {0}, title[256] = {0};
    uint32_t text_va = pe_u32(a + 4), title_va = pe_u32(a + 8);
    int read = text_va ? r86_window_text(b, text_va, text, sizeof text / sizeof *text, value) : 1;
    if (read == 1 && title_va) read = r86_window_text(b, title_va, title, sizeof title / sizeof *title, value);
    if (read != 1) return read;
#ifdef _WIN32
    *value = (uint32_t)MessageBoxExW(owner ? owner->host.window : NULL, (const WCHAR *)text,
                                     title_va ? (const WCHAR *)title : NULL, type,
                                     words == 5 ? (WORD)pe_u32(a + 16) : 0);
    if (!*value) *b->last_error = GetLastError();
#else
    (void)words;
    unsigned buttons = type & 15;
    *value = buttons == 0 ? 1 : buttons == 4 ? 7 : 2;
#endif
    return 1;
}

int r86_window_modal(R86WindowBridge *b, const char *name, uint32_t va, uint32_t *argc, uint32_t *value)
{
    int modal = !strcmp(name, "DialogBoxParamW");
    unsigned words = modal || !strcmp(name, "MessageBoxExW") ? 5 : !strcmp(name, "MessageBoxW") ? 4 : 0;
    if (!words) {
#ifdef _WIN32
        if (active_dialog && active_dialog->bridge == b)
            return r86_modal_items(active_dialog, name, va, argc, value);
#endif
        return 0;
    }
    const uint8_t *a = r86_process_span(b->process, va, words * 4, 0);
    if (!a || *argc < words) { *value = va; return -1; }
    *argc = words;
    return modal ? dialog_box(b, a, value) : message_box(b, a, words, value);
}
