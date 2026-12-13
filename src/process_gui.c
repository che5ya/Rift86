#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
/* Win86emu ole32/comctl32/user32 stubs supply the guest stdcall arities.
 * Marshal the two DWORDs of INITCOMMONCONTROLSEX and copy each message name
 * before calling Windows. These APIs never receive a guest pointer. */
#include "process_gui.h"
#include "pe_bytes.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <ole2.h>
#else
#include <locale.h>
#include <wctype.h>
#endif

typedef enum {
    UNKNOWN, OLE_INIT, OLE_CLOSE, DROP_REGISTER, DROP_REVOKE, CONTROLS,
    REGISTER_MESSAGE, REGISTER_FORMAT, CARET_BLINK, DOUBLE_CLICK_TIME, CLIPBOARD_FORMAT_AVAILABLE,
    COM_CREATE, IME_CONTEXT, IME_RELEASE, IME_NOTIFY
} GuiOp;
static const struct { const char *dll, *name; GuiOp op; } exports[] = {
    {"OLE32.dll", "OleInitialize", OLE_INIT},
    {"OLE32.dll", "OleUninitialize", OLE_CLOSE},
    {"OLE32.dll", "RegisterDragDrop", DROP_REGISTER},
    {"OLE32.dll", "RevokeDragDrop", DROP_REVOKE},
    {"OLE32.dll", "CoCreateInstance", COM_CREATE},
    {"COMCTL32.dll", "InitCommonControlsEx", CONTROLS},
    {"USER32.dll", "RegisterWindowMessageW", REGISTER_MESSAGE},
    {"USER32.dll", "RegisterClipboardFormatW", REGISTER_FORMAT},
    {"USER32.dll", "IsClipboardFormatAvailable", CLIPBOARD_FORMAT_AVAILABLE},
    {"USER32.dll", "GetCaretBlinkTime", CARET_BLINK}, {"USER32.dll", "GetDoubleClickTime", DOUBLE_CLICK_TIME},
    {"IMM32.dll", "ImmGetContext", IME_CONTEXT}, {"IMM32.dll", "ImmReleaseContext", IME_RELEASE},
    {"IMM32.dll", "ImmNotifyIME", IME_NOTIFY}
};

static GuiOp operation(const R86ProcessImport *s)
{
    for (size_t i = 0; i < sizeof exports / sizeof exports[0]; ++i)
        if (!strcmp(s->name, exports[i].name) && r86_same_dll(s->dll, exports[i].dll))
            return exports[i].op;
    return UNKNOWN;
}

int r86_gui_supported(const R86ProcessImport *symbol)
{
    return operation(symbol) != UNKNOWN;
}

static uint32_t ole_initialize(R86GuiBridge *b, uint32_t reserved)
{
    if (reserved) return UINT32_C(0x80070057); /* E_INVALIDARG */
    if (b->ole_depth == UINT_MAX) return UINT32_C(0x8007000e);
#ifdef _WIN32
    HRESULT result = OleInitialize(NULL);
    if (SUCCEEDED(result)) ++b->ole_depth;
    return (uint32_t)result;
#else
    /* The headless process can initialize its apartment. No COM objects
     * are created here; those have separate APIs and lifetimes. */
    return b->ole_depth++ ? 1 : 0; /* S_FALSE / S_OK */
#endif
}

static void ole_uninitialize(R86GuiBridge *b)
{
    if (b->ole_depth) {
#ifdef _WIN32
        OleUninitialize();
#endif
        --b->ole_depth;
    }
}

static int fail(R86GuiBridge *b, uint32_t err, uint32_t *value)
{
    b->platform->last_error = err;
    *value = 0;
    return 1;
}

static int fault(uint32_t *value, uint32_t va)
{
    *value = va;
    return -1;
}

static int init_controls(R86GuiBridge *b, uint32_t va, uint32_t *value)
{
    if (!va) return fail(b, 87, value);
    const uint8_t *ic = r86_process_span(b->platform->process, va, 8, 0);
    if (!ic) return fault(value, va);
    uint32_t groups = pe_u32(ic + 4);
    if (pe_u32(ic) != 8 || (groups & ~UINT32_C(0xffff))) return fail(b, 87, value);
#ifdef _WIN32
    INITCOMMONCONTROLSEX native = {sizeof native, groups};
    if (!InitCommonControlsEx(&native)) return fail(b, GetLastError(), value);
#endif
    b->control_groups |= groups;
    *value = 1;
    return 1;
}

#ifndef _WIN32
struct R86WindowMessage {
    R86WindowMessage *next;
    uint32_t id;
    uint16_t name[];
};

/* The headless runner has one guest desktop per process. */
static int register_message(R86GuiBridge *b, uint16_t *name, size_t units, uint32_t *value)
{
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!locale) return fail(b, 8, value);
    for (size_t i = 0; i < units; ++i) {
        wint_t upper = towupper_l(name[i], locale);
        if (upper <= UINT16_MAX) name[i] = (uint16_t)upper;
    }
    freelocale(locale);
    size_t bytes = (units + 1) * sizeof *name;
    for (R86WindowMessage *s = b->messages; s; s = s->next) {
        size_t i = 0;
        while (name[i] && name[i] == s->name[i]) ++i;
        if (name[i] == s->name[i]) {
            *value = s->id;
            return 1;
        }
    }
    uint32_t id = b->messages ? b->messages->id + 1 : 0xc000;
    if (id > 0xffff) return fail(b, 8, value);
    R86WindowMessage *msg = malloc(sizeof *msg + bytes);
    if (!msg) return fail(b, 8, value);
    msg->next = b->messages;
    msg->id = id;
    memcpy(msg->name, name, bytes);
    b->messages = msg;
    *value = id;
    return 1;
}
#endif

static int registered_name(R86GuiBridge *b, GuiOp op, uint32_t va, uint32_t *value)
{
    uint16_t name[256]; /* MAX_ATOM_LEN + NUL, in UTF-16 code units. */
    if (!va) return fail(b, 87, value);
    for (size_t i = 0; i < sizeof name / sizeof name[0]; ++i) {
        const uint8_t *u = r86_process_span(b->platform->process, va, 2, 0);
        if (!u) return fault(value, va);
        name[i] = pe_u16(u);
        if (!name[i]) {
            if (!i) return fail(b, 87, value);
#ifdef _WIN32
            WCHAR native[256];
            for (size_t j = 0; j <= i; ++j) native[j] = (WCHAR)name[j];
            *value = op == REGISTER_FORMAT ? RegisterClipboardFormatW(native) : RegisterWindowMessageW(native);
            return *value ? 1 : fail(b, GetLastError(), value);
#else
            (void)op;
            return register_message(b, name, i, value);
#endif
        }
        if (va > UINT32_MAX - 2) return fault(value, va);
        va += 2;
    }
    return fail(b, 87, value);
}

static int drop_target(R86GuiBridge *b, GuiOp op, uint32_t va, uint32_t *argc, uint32_t *value)
{
    uint32_t words = op == DROP_REGISTER ? 2 : 1;
    if (*argc < words || !r86_process_span(b->platform->process, va, words * 4, 0))
        return fault(value, va);
    *argc = words;
    /* Scintilla treats drop registration as optional. A guest COM vtable
     * needs a separate proxy before it can be registered with native OLE. */
    *value = op == DROP_REGISTER ? UINT32_C(0x80004001) /* E_NOTIMPL */
                                 : UINT32_C(0x80040100); /* DRAGDROP_E_NOTREGISTERED */
    return 1;
}

static int unavailable_com_class(R86GuiBridge *b, uint32_t va, uint32_t *argc, uint32_t *value)
{
    R86Process *process = b->platform->process;
    const uint8_t *a = r86_process_span(process, va, 20, 0);
    if (*argc < 5 || !a) return fault(value, va);
    *argc = 5;
    uint32_t output = pe_u32(a + 16);
    if (!output) { *value = UINT32_C(0x80004003); return 1; } /* E_POINTER */
    uint8_t *out = r86_process_span(process, output, 4, 1);
    if (!out) return fault(value, output);
    uint32_t clsid = pe_u32(a), iid = pe_u32(a + 12);
    if (clsid && !r86_process_span(process, clsid, 16, 0)) return fault(value, clsid);
    if (iid && !r86_process_span(process, iid, 16, 0)) return fault(value, iid);
    r86_put_u32(out, 0);
    /* No guest class registration or interface proxy exists in this process. */
    *value = clsid && iid ? UINT32_C(0x80040154) : UINT32_C(0x80070057);
    return 1;
}

int r86_gui_dispatch(R86GuiBridge *b, const R86ProcessImport *symbol, uint32_t args_va,
                     uint32_t *argc, uint32_t *value)
{
    GuiOp op = operation(symbol);
    if (op == UNKNOWN) return 0;
    if (op == COM_CREATE) return unavailable_com_class(b, args_va, argc, value);
    if (op >= IME_CONTEXT) {
        unsigned words = op == IME_CONTEXT ? 1 : op == IME_RELEASE ? 2 : 4;
        if (*argc < words || !r86_process_span(b->platform->process, args_va, 4 * words, 0))
            return fault(value, args_va);
        /* Guest composition is unavailable until HIMC and WM_IME data are translated. */
        *argc = words;
        *value = 0;
        return 1;
    }
    if (op == DROP_REGISTER || op == DROP_REVOKE)
        return drop_target(b, op, args_va, argc, value);
    if (op == CARET_BLINK || op == DOUBLE_CLICK_TIME) {
        *argc = 0;
#ifdef _WIN32
        *value = op == CARET_BLINK ? GetCaretBlinkTime() : GetDoubleClickTime();
#else
        *value = op == CARET_BLINK ? 530 : 500; /* Headless desktop defaults, milliseconds. */
#endif
        return 1;
    }
    if (op == OLE_CLOSE) {
        ole_uninitialize(b);
        *argc = 0;
        *value = 0; /* Void return. */
        return 1;
    }
    if (!*argc) return fault(value, args_va);
    const uint8_t *frame = r86_process_span(b->platform->process, args_va, 4, 0);
    if (!frame) return fault(value, args_va);
    *argc = 1;
    uint32_t arg = pe_u32(frame);
    if (op == CLIPBOARD_FORMAT_AVAILABLE) {
        *value = 0; /* No data has been provided to the guest clipboard. */
        return 1;
    }
    if (op == CONTROLS) return init_controls(b, arg, value);
    if (op == REGISTER_MESSAGE || op == REGISTER_FORMAT) return registered_name(b, op, arg, value);
    *value = ole_initialize(b, arg);
    return 1;
}

void r86_gui_close(R86GuiBridge *b)
{
    while (b->ole_depth) ole_uninitialize(b);
#ifndef _WIN32
    while (b->messages) {
        R86WindowMessage *s = b->messages;
        b->messages = s->next;
        free(s);
    }
#endif
}
