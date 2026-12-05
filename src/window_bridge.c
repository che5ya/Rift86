/* Win86emu's yact_RegisterClassW substitutes a native WindowProc and saves
 * the guest procedure (user32_impl.cpp, 71c723f). Here the guest WNDCLASSW
 * stays in mapped memory, and the bridge owns the class and its window. */
#include "window_bridge.h"
#include "window_imports.h"
#include "win86_adapter.h"

#include <string.h>

void r86_window_bridge_init(R86WindowBridge *b, const R86PeImage *image)
{
    *b = (R86WindowBridge){.image = image, .next_hwnd = 0x10001, .next_atom = 0xc000};
}

void r86_window_bridge_close(R86WindowBridge *b)
{
    r86_window_host_close(&b->host);
    b->hwnd = b->atom = b->wndproc = 0;
}

static const uint8_t *span(const R86PeImage *image, uint32_t address, size_t length)
{
    if (address < image->base)
        return NULL;
    size_t offset = address - image->base;
    if (offset >= image->size || length > image->size - offset)
        return NULL;
    return image->bytes + offset;
}

static uint32_t dword(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

/* Return 1 for a complete nonempty UTF-16 name, 0 for an invalid name,
 * and -1 on an unmapped read. Store a copy independent of mutable guest RAM. */
static int read_name(const R86PeImage *image, uint32_t address, uint16_t *name, uint32_t *value)
{
    int needs_low = 0;
    for (size_t i = 0; i <= R86_CLASS_NAME_UNITS; ++i) {
        const uint8_t *p = span(image, address, 2);
        if (!p)
            return fault(value, address);
        unsigned unit = p[0] | ((unsigned)p[1] << 8);
        name[i] = (uint16_t)unit;
        if (!unit)
            return i != 0 && !needs_low;
        if (needs_low != (unit >= 0xdc00 && unit <= 0xdfff))
            return 0;
        needs_low = unit >= 0xd800 && unit <= 0xdbff;
        /* A valid two-byte span is below the exclusive guest mapping end,
         * which itself fits in 32 bits. */
        address += 2;
    }
    return 0;
}

static uint16_t fold_ascii(uint16_t unit)
{
    return unit >= 'A' && unit <= 'Z' ? (uint16_t)(unit + 'a' - 'A') : unit;
}

static int matches_class(const R86WindowBridge *b, uint32_t class_id, uint32_t *value)
{
    if (!b->atom)
        return 0;
    if (class_id <= UINT16_MAX)
        return class_id == b->atom;
    uint16_t name[R86_CLASS_NAME_UNITS + 1];
    int ok = read_name(b->image, class_id, name, value);
    if (ok != 1)
        return ok;
    for (size_t i = 0; name[i] || b->name[i]; ++i)
        if (fold_ascii(name[i]) != fold_ascii(b->name[i]))
            return 0;
    return 1;
}

static uint32_t on_message(void *context, uint32_t message, uint32_t wparam, uint32_t lparam)
{
    R86WindowBridge *b = context;
    if (!b->hwnd || message < 0x8000 || message > 0xbfff ||
        b->callback_error.status != R86_RETURNED)
        return 0;
    uint32_t args[] = {b->hwnd, message, wparam, lparam};
    R86Win86Outcome outcome = r86_win86_callback(b->wndproc, args);
    if (outcome.result.status == R86_RETURNED)
        return outcome.cpu.eax;
    if (b->callback_error.status == R86_RETURNED)
        b->callback_error = outcome.result;
    return 0;
}

static int register_class(R86WindowBridge *b, uint32_t address, uint32_t *value)
{
    if (!address || b->atom || b->next_atom > UINT16_MAX)
        return 1;
    const uint8_t *wc = span(b->image, address, 40);
    if (!wc)
        return fault(value, address);
    /* IA-32 WNDCLASSW: lpfnWndProc, hInstance and lpszClassName are the
     * only fields supported by this private class. */
    for (unsigned i = 0; i < 10; ++i)
        if (i != 1 && i != 4 && i != 9 && dword(wc + 4 * i))
            return 1;
    uint32_t proc = dword(wc + 4), class_name = dword(wc + 36);
    if (dword(wc + 16) != b->image->base || !proc || !class_name)
        return 1;
    uint32_t code = b->image->base + b->image->code_rva;
    if (proc < code || proc - code >= b->image->code_size)
        return fault(value, proc);
    uint16_t name[R86_CLASS_NAME_UNITS + 1] = {0};
    int ok = read_name(b->image, class_name, name, value);
    if (ok < 1)
        return ok < 0 ? -1 : 1;
    if (r86_window_host_register(&b->host, on_message, b)) {
        memcpy(b->name, name, sizeof name);
        b->wndproc = proc;
        *value = b->atom = b->next_atom++;
    }
    return 1;
}

static int create_window(R86WindowBridge *b, const uint32_t *a, uint32_t *value)
{
    if (b->hwnd || !b->next_hwnd || a[0] || a[2] ||
        a[3] != UINT32_C(0x80000000) || a[10] != b->image->base || a[11])
        return 1;
    for (unsigned i = 4; i <= 9; ++i)
        if (a[i]) return 1;
    int match = matches_class(b, a[1], value);
    if (match == 1 && r86_window_host_create(&b->host))
        *value = b->hwnd = b->next_hwnd++;
    return match < 0 ? -1 : 1;
}

static int send_message(R86WindowBridge *b, const uint32_t *a, uint32_t *value)
{
    if (b->hwnd && a[0] == b->hwnd && a[1] >= 0x8000 && a[1] <= 0xbfff)
        *value = r86_window_host_send(&b->host, a[1], a[2], a[3]);
    if (b->callback_error.status != R86_RETURNED)
        return fault(value, b->callback_error.instruction_address);
    return 1;
}

static int unregister_class(R86WindowBridge *b, const uint32_t *a, uint32_t *value)
{
    if (b->hwnd || a[1] != b->image->base)
        return 1;
    int match = matches_class(b, a[0], value);
    if (match == 1 && r86_window_host_unregister(&b->host)) {
        b->wndproc = b->atom = 0;
        *value = 1;
    }
    return match < 0 ? -1 : 1;
}

static unsigned arg_count(uint32_t target)
{
    switch (target) {
    case R86_API_REGISTER_CLASS_W: return 1;
    case R86_API_CREATE_WINDOW_EX_W: return 12;
    case R86_API_SEND_MESSAGE_W: return 4;
    case R86_API_DESTROY_WINDOW: return 1;
    case R86_API_UNREGISTER_CLASS_W: return 2;
    default: return 0;
    }
}

int r86_window_dispatch(void *context, uint32_t target, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    R86WindowBridge *b = context;
    unsigned n = arg_count(target);
    if (!n)
        return 0;
    const uint8_t *frame = span(b->image, args_va, 4 * n);
    if (*argc < n || !frame)
        return fault(value, args_va);
    uint32_t a[12];
    for (unsigned i = 0; i < n; ++i)
        a[i] = dword(frame + 4 * i);
    *argc = n;
    *value = 0;
    switch (target) {
    case R86_API_REGISTER_CLASS_W: return register_class(b, a[0], value);
    case R86_API_CREATE_WINDOW_EX_W: return create_window(b, a, value);
    case R86_API_SEND_MESSAGE_W: return send_message(b, a, value);
    case R86_API_UNREGISTER_CLASS_W: return unregister_class(b, a, value);
    default: /* DestroyWindow, established by arg_count. */
        if (b->hwnd && a[0] == b->hwnd && r86_window_host_destroy(&b->host)) {
            b->hwnd = 0;
            *value = 1;
        }
        return 1;
    }
}
