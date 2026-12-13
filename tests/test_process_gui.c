#include "process_gui.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <ole2.h>
#endif

enum { BASE = 0x400000 };
static uint8_t ram[1024];
static R86PeImage image = {.base = BASE, .size = sizeof ram, .bytes = ram};
static R86Process process = {.image = &image};
static R86PlatformBridge platform = {.process = &process};
static R86GuiBridge gui = {.platform = &platform};

static uint32_t invoke(const char *dll, const char *name, uint32_t arg, int expected)
{
    R86ProcessImport s = {dll, name};
    uint32_t argc = 5, value = UINT32_MAX;
    r86_put_u32(ram, arg);
    assert(r86_gui_supported(&s));
    assert(r86_gui_dispatch(&gui, &s, BASE, &argc, &value) == expected);
    assert(argc == (strcmp(name, "OleUninitialize") ? 1u : 0u));
    return value;
}

static void test_ole(void)
{
    assert(invoke("OLE32.dll", "OleInitialize", 1, 1) == UINT32_C(0x80070057));
    assert(!gui.ole_depth);
    assert(!invoke("ole32.dll", "OleInitialize", 0, 1));
    assert(invoke("OLE32.dll", "OleInitialize", 0, 1) == 1 && gui.ole_depth == 2);
    invoke("OLE32.dll", "OleUninitialize", 0, 1);
    assert(gui.ole_depth == 1);
    r86_gui_close(&gui);
    assert(!gui.ole_depth);
    assert(!invoke("OLE32.dll", "OleInitialize", 0, 1));
    invoke("ole32.dll", "OleUninitialize", 0, 1);
    invoke("ole32.dll", "OleUninitialize", 0, 1);
    assert(!gui.ole_depth);
#ifdef _WIN32
    assert(SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)));
    assert(invoke("OLE32.dll", "OleInitialize", 0, 1) == (uint32_t)RPC_E_CHANGED_MODE);
    assert(!gui.ole_depth);
    r86_gui_close(&gui);
    CoUninitialize();
#endif
}

static void test_controls(void)
{
    r86_put_u32(ram + 64, 8);
    r86_put_u32(ram + 68, 0x6ff); /* Notepad2 4.2.25 WinMain. */
    assert(invoke("COMCTL32.dll", "InitCommonControlsEx", BASE + 64, 1) == 1);
    assert(gui.control_groups == 0x6ff);
#ifdef _WIN32
    HWND bar = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_POPUP, 0, 0, 0, 0,
                               NULL, NULL, GetModuleHandleW(NULL), NULL);
    assert(bar && DestroyWindow(bar));
#endif
    r86_put_u32(ram + 64, 4);
    assert(!invoke("comctl32.dll", "InitCommonControlsEx", BASE + 64, 1));
    assert(platform.last_error == 87 && gui.control_groups == 0x6ff);
    uint32_t tail = BASE + (uint32_t)sizeof ram - 4;
    assert(invoke("COMCTL32.dll", "InitCommonControlsEx", tail, -1) == tail);
}

static void test_optional_drop_target(void)
{
    const R86ProcessImport registration = {"ole32.dll", "RegisterDragDrop"};
    r86_put_u32(ram, 0x10001);
    r86_put_u32(ram + 4, BASE + 64);
    uint32_t argc = 5, value;
    assert(r86_gui_supported(&registration));
    assert(r86_gui_dispatch(&gui, &registration, BASE, &argc, &value) == 1);
    assert(argc == 2 && value == UINT32_C(0x80004001)); /* E_NOTIMPL */
    const R86ProcessImport revocation = {"OLE32.dll", "RevokeDragDrop"};
    assert(invoke(revocation.dll, revocation.name, 0x10001, 1) == UINT32_C(0x80040100));
    argc = 1;
    assert(r86_gui_dispatch(&gui, &registration, BASE, &argc, &value) == -1 && value == BASE);
}

static void test_com_class_unavailable(void)
{
    const R86ProcessImport call = {"ole32.dll", "CoCreateInstance"};
    r86_put_u32(ram, BASE + 64);      /* CLSID */
    r86_put_u32(ram + 4, 0);          /* outer IUnknown */
    r86_put_u32(ram + 8, 1);          /* CLSCTX_INPROC_SERVER */
    r86_put_u32(ram + 12, BASE + 80); /* IID */
    r86_put_u32(ram + 16, BASE + 96); /* interface output */
    r86_put_u32(ram + 96, UINT32_MAX);
    uint32_t count = 5, value;
    assert(r86_gui_supported(&call));
    assert(r86_gui_dispatch(&gui, &call, BASE, &count, &value) == 1);
    assert(count == 5 && value == UINT32_C(0x80040154) && !pe_u32(ram + 96));
    r86_put_u32(ram + 12, BASE + (uint32_t)sizeof ram - 8);
    count = 5;
    assert(r86_gui_dispatch(&gui, &call, BASE, &count, &value) == -1 && value == BASE + sizeof ram - 8);
}

static void test_message(void)
{
    static const char taskbar[] = "TaskbarCreated";
    for (size_t i = 0; i < sizeof taskbar; ++i) ram[64 + i * 2] = (uint8_t)taskbar[i];
    uint32_t id = invoke("USER32.dll", "RegisterWindowMessageW", BASE + 64, 1);
    assert(id >= 0xc000 && id <= 0xffff);
    assert(invoke("user32.dll", "RegisterWindowMessageW", BASE + 64, 1) == id);
#ifdef _WIN32
    assert(id == RegisterWindowMessageW(L"TaskbarCreated"));
#endif
    uint32_t format = invoke("USER32.dll", "RegisterClipboardFormatW", BASE + 64, 1);
    assert(format >= 0xc000 && format <= 0xffff);
    assert(invoke("USER32.dll", "RegisterClipboardFormatW", BASE + 64, 1) == format);
#ifdef _WIN32
    assert(format == RegisterClipboardFormatW(L"TaskbarCreated"));
#endif
    ram[64] = 't';
    assert(invoke("USER32.dll", "RegisterWindowMessageW", BASE + 64, 1) == id);
    ram[66] = 'x';
    assert(invoke("USER32.dll", "RegisterWindowMessageW", BASE + 64, 1) != id);
    uint32_t tail = BASE + (uint32_t)sizeof ram - 1;
    assert(invoke("USER32.dll", "RegisterWindowMessageW", tail, -1) == tail);
    assert(!invoke("USER32.dll", "RegisterWindowMessageW", 0, 1) && platform.last_error == 87);
    R86ProcessImport wrong = {"KERNEL32.dll", "RegisterWindowMessageW"};
    uint32_t argc = 0, value;
    assert(!r86_gui_supported(&wrong) && !r86_gui_dispatch(&gui, &wrong, BASE, &argc, &value));
    wrong.dll = "USER32.dll";
    assert(r86_gui_dispatch(&gui, &wrong, BASE, &argc, &value) == -1 && value == BASE);
}

int main(void)
{
    const R86ProcessImport timing[] = {{"USER32.dll","GetCaretBlinkTime"}, {"USER32.dll","GetDoubleClickTime"}};
#ifdef _WIN32
    const uint32_t expected[] = {GetCaretBlinkTime(), GetDoubleClickTime()};
#else
    const uint32_t expected[] = {530, 500};
#endif
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t argc = 0, value;
        assert(r86_gui_dispatch(&gui, timing+i, 0, &argc, &value) == 1 && !argc && value == expected[i]);
    }
    test_ole();
    test_optional_drop_target();
    test_com_class_unavailable();
    test_controls();
    memset(ram, 0, sizeof ram);
    test_message();
    r86_gui_close(&gui);
    puts("PASS: guest apartment lifetime, common-control classes and registered message IDs");
    return 0;
}
