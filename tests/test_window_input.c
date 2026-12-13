#include "window_host.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#endif

enum {
    WM_CLOSE_ID = 0x10, WM_CHAR_ID = 0x102, WM_COMMAND_ID = 0x111,
    FILE_SAVE_ID = 40004, SCI_LENGTH = 2006, SCI_CHAR_AT = 2007, SCI_GOTO_LINE = 2024
};
static const uint32_t callback_result = UINT32_C(0x87654321);
static unsigned calls;
static int frame_ready = 1;
static R86WindowHost *recipient, *nested_target;
static uint32_t last_message, last_wp, last_lp;

static int ready(void) { return frame_ready; }

static uint32_t capture(void *context, uint32_t message, uint32_t wp, uint32_t lp)
{
    ++calls;
    recipient = context;
    last_message = message;
    last_wp = wp;
    last_lp = lp;
    if (nested_target) {
        R86WindowHost *target = nested_target;
        nested_target = NULL;
        uint32_t nested_result = UINT32_MAX;
        assert(r86_window_host_input(target, WM_COMMAND_ID, FILE_SAVE_ID, 0, &nested_result));
        assert(nested_result == (target == context ? 0 : callback_result));
    }
    return callback_result;
}

static void register_class(R86WindowHostClass *cls, const char *name)
{
    uint16_t wide[32];
    size_t i = 0;
    do {
        assert(i < sizeof wide / sizeof wide[0]);
        wide[i++] = (uint8_t)*name;
    } while (*name++);
    assert(r86_window_host_register(cls, wide, 0, NULL));
}

static void open_window(R86WindowHost *host, R86WindowHostClass *cls, R86WindowHost *parent)
{
    R86WindowPlacement placement = {.parent = parent, .style = parent ? 0x40000000u : 0x80000000u};
    assert(r86_window_host_create(host, cls, &placement, capture, host));
    host->input_ready = ready;
}

static void delivered(R86WindowHost *host, uint32_t message, uint32_t wp, uint32_t lp)
{
    uint32_t result = 0;
    unsigned before = calls;
    assert(r86_window_host_input(host, message, wp, lp, &result));
    assert(calls == before + 1 && recipient == host && result == callback_result);
    assert(last_message == message && last_wp == wp && last_lp == lp);
}

static void rejected(R86WindowHost *host, uint32_t message, uintptr_t wp, uintptr_t lp)
{
    uint32_t result = 0;
    unsigned before = calls;
    assert(!r86_window_host_input(host, message, wp, lp, &result));
    assert(calls == before);
}

static void suppressed(R86WindowHost *host)
{
    unsigned before = calls;
    uint32_t result = UINT32_MAX;
    assert(r86_window_host_input(host, SCI_LENGTH, 0, 0, &result));
    assert(calls == before && result == 0);
}

static void editor_inputs(R86WindowHost *editor)
{
    const uint32_t queries[] = {SCI_LENGTH, 2137, 2143, 2145, 2312, 2315};
    for (size_t i = 0; i < sizeof queries / sizeof queries[0]; ++i) {
        delivered(editor, queries[i], 0, 0);
        rejected(editor, queries[i], 1, 0);
        rejected(editor, queries[i], 0, 1);
    }
    const uint32_t indexed[] = {SCI_CHAR_AT, SCI_GOTO_LINE};
    for (size_t i = 0; i < sizeof indexed / sizeof indexed[0]; ++i) {
        delivered(editor, indexed[i], 0, 0);
        delivered(editor, indexed[i], INT32_MAX, 0);
        rejected(editor, indexed[i], UINT32_C(0x80000000), 0);
        rejected(editor, indexed[i], 0, 1);
    }
    delivered(editor, WM_CHAR_ID, 0xd55c, 1);
    delivered(editor, 0x0f, 0, 0); /* WM_PAINT */
    delivered(editor, 5, 0, 0x01900280); /* WM_SIZE */
    delivered(editor, 7, 0, 0); /* WM_SETFOCUS */
    delivered(editor, 0x201, 1, 0x000a0010); /* WM_LBUTTONDOWN */
    delivered(editor, 0x100, 0x28, 0x00500001); /* WM_KEYDOWN, down arrow */
    rejected(editor, 0x0f, 1, 0); /* A native DC or guest PAINTSTRUCT is not a scalar. */
    rejected(editor, WM_CHAR_ID, 0x10000, 1);
    rejected(editor, WM_CHAR_ID, 0xd55c, 0);
    rejected(editor, WM_COMMAND_ID, FILE_SAVE_ID, 0);
    rejected(editor, WM_CLOSE_ID, 0, 0);
    rejected(editor, 2182, 32, 0x1000); /* SCI_GETTEXT carries a pointer. */
#if UINTPTR_MAX > UINT32_MAX
    uintptr_t high = (uintptr_t)UINT32_MAX + 1;
    rejected(editor, SCI_CHAR_AT, high + 7, 0);
    rejected(editor, WM_CHAR_ID, 0xd55c, high + 1);
    rejected(editor, 0x200, 1, high);
#endif
}

#ifdef _WIN32
/* Like the GUI driver, the sending thread does not own the editor HWND. */
static DWORD WINAPI send_to_editor(void *context)
{
    HWND hwnd = context;
    DWORD_PTR result = 0;
    if (!SendMessageTimeoutW(hwnd, SCI_CHAR_AT, 7, 0, SMTO_BLOCK, 3000, &result) ||
        (uint32_t)result != callback_result) return 1;
    if (!SendMessageTimeoutW(hwnd, SCI_CHAR_AT, 7, 1, SMTO_BLOCK, 3000, &result) ||
        result) return 2;
    if (!SendMessageTimeoutW(hwnd, WM_CLOSE, 0, 1, SMTO_BLOCK, 3000, &result) ||
        result || !IsWindow(hwnd)) return 3;
    return 0;
}

static void native_input(R86WindowHost *editor)
{
    unsigned before = calls;
    HANDLE sender = CreateThread(NULL, 0, send_to_editor, editor->window, 0, NULL);
    assert(sender);
    for (;;) {
        DWORD status = MsgWaitForMultipleObjects(1, &sender, FALSE, 5000, QS_ALLINPUT);
        if (status == WAIT_OBJECT_0) break;
        assert(status == WAIT_OBJECT_0 + 1);
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    }
    DWORD exit_code = 1;
    assert(GetExitCodeThread(sender, &exit_code) && exit_code == 0);
    assert(CloseHandle(sender));
    assert(calls == before + 1 && recipient == editor);
    assert(last_message == SCI_CHAR_AT && last_wp == 7 && last_lp == 0);
}

static void native_toolbar(R86WindowHost *frame, R86WindowHost *orphan)
{
    InitCommonControls();
    R86WindowHostClass cls = {0};
    R86WindowHost toolbar = {0};
    R86WindowPlacement p = {.parent = frame, .style = 0x40000000u, .control = R86_CONTROL_TOOLBAR};
    r86_window_host_control_class(&cls);
    assert(r86_window_host_create(&toolbar, &cls, &p, NULL, NULL));
    toolbar.guest_hwnd = 0x10052;
    unsigned before = calls;
    LRESULT result = SendMessageW(frame->window, WM_COMMAND, 3012, (LPARAM)toolbar.window);
    assert((uint32_t)result == callback_result && calls == before + 1 && recipient == frame);
    assert(last_message == WM_COMMAND && last_wp == 3012 && last_lp == toolbar.guest_hwnd);
    SendMessageW(frame->window, WM_COMMAND, 3012, (LPARAM)orphan->window);
    SendMessageW(frame->window, WM_COMMAND, 0x10000 | 3012, (LPARAM)toolbar.window);
    assert(calls == before + 1);
    assert(r86_window_host_destroy(&toolbar));
}

static uintptr_t expected_popup;

static uint32_t menu_id(void *context, uintptr_t native)
{
    (void)context;
    return native == expected_popup ? 0x75000001 : 0;
}

static void native_popup(R86WindowHost *frame)
{
    HMENU popup = CreatePopupMenu();
    assert(popup);
    frame->menu_id = menu_id;
    expected_popup = (uintptr_t)popup;
    unsigned before = calls;
    SendMessageW(frame->window, WM_INITMENUPOPUP, (WPARAM)popup, 3);
    assert(calls == before + 1 && recipient == frame);
    assert(last_message == WM_INITMENUPOPUP && last_wp == 0x75000001 && last_lp == 3);
    SendMessageW(frame->window, WM_INITMENUPOPUP, (WPARAM)popup, 0x10000);
    SendMessageW(frame->window, WM_INITMENUPOPUP, 0, 3);
    assert(calls == before + 1);
    assert(DestroyMenu(popup));
}
#endif

static void exercise_main(const char *name, R86WindowHostClass *editor_class)
{
    R86WindowHostClass main_class = {0};
    R86WindowHost main = {0}, editor = {0};
    register_class(&main_class, name);
    open_window(&main, &main_class, NULL);
    open_window(&editor, editor_class, &main);
    main.accept_input = 1;
    rejected(&editor, SCI_LENGTH, 0, 0); /* Native window exists before guest creation. */
    editor.accept_input = 1;
    editor.input_ready = NULL;
    suppressed(&editor);
    editor.input_ready = ready;
    frame_ready = 0;
    suppressed(&editor);
    frame_ready = 1;
    main.accept_input = 0;
    rejected(&editor, SCI_LENGTH, 0, 0);
    main.accept_input = 1;
    editor_inputs(&editor);
    /* An owned popup has a Win32 owner but is not part of the editor child tree. */
    R86WindowHost popup = {0};
    R86WindowPlacement owned = {.style = 0x80000000u, .parent = &main};
    assert(r86_window_host_create(&popup, editor_class, &owned, capture, &popup));
    popup.accept_input = 1;
    popup.input_ready = ready;
    rejected(&popup, SCI_LENGTH, 0, 0);
    assert(r86_window_host_destroy(&popup));
#ifdef _WIN32
    native_input(&editor);
#endif
    delivered(&main, WM_COMMAND_ID, FILE_SAVE_ID, 0);
    delivered(&main, 5, 0, 0x01900280);
    delivered(&main, WM_CLOSE_ID, 0, 0);
    rejected(&main, WM_COMMAND_ID, 0x20000 | FILE_SAVE_ID, 0);
    rejected(&main, WM_COMMAND_ID, FILE_SAVE_ID, 1);
    rejected(&main, WM_CLOSE_ID, 0, 1);
    rejected(&main, SCI_LENGTH, 0, 0);
    nested_target = &main;
    delivered(&main, WM_COMMAND_ID, FILE_SAVE_ID, 0);
    assert(!nested_target);
    unsigned before = calls;
    nested_target = &main;
    uint32_t result;
    assert(r86_window_host_input(&editor, SCI_CHAR_AT, 2, 0, &result));
    assert(result == callback_result && calls == before + 2 && !nested_target);
    delivered(&main, WM_COMMAND_ID, FILE_SAVE_ID, 0);

    assert(r86_window_host_destroy(&main));
    rejected(&editor, SCI_CHAR_AT, 0, 0);
    rejected(&main, WM_CLOSE_ID, 0, 0);
    assert(r86_window_host_unregister(&main_class));
}

static void wrong_classes(R86WindowHostClass *editor_class)
{
    R86WindowHostClass other_class = {0}, main_class = {0};
    R86WindowHost other = {0}, editor = {0}, orphan = {0}, nested_main = {0};
    register_class(&other_class, "Notepad2Helper");
    register_class(&main_class, "Notepad2");
    open_window(&other, &other_class, NULL);
    open_window(&editor, editor_class, &other);
    open_window(&nested_main, &main_class, &other);
    open_window(&orphan, editor_class, NULL);
    other.accept_input = editor.accept_input = nested_main.accept_input = orphan.accept_input = 1;
    rejected(&other, WM_COMMAND_ID, FILE_SAVE_ID, 0);
    rejected(&editor, SCI_LENGTH, 0, 0);
    rejected(&nested_main, WM_CLOSE_ID, 0, 0);
    rejected(&orphan, SCI_LENGTH, 0, 0);
    assert(r86_window_host_destroy(&orphan));
    assert(r86_window_host_destroy(&other));
    assert(r86_window_host_unregister(&other_class));
    assert(r86_window_host_unregister(&main_class));
}

static void viewer_input(void)
{
    R86WindowHostClass frame_class = {0}, canvas_class = {0};
    R86WindowHost frame = {0}, canvas = {0}, orphan = {0};
    register_class(&frame_class, "SUMATRA_PDF_FRAME");
    register_class(&canvas_class, "SUMATRA_PDF_CANVAS");
    open_window(&frame, &frame_class, NULL);
    open_window(&canvas, &canvas_class, &frame);
    open_window(&orphan, &canvas_class, NULL);
    frame.accept_input = canvas.accept_input = orphan.accept_input = 1;
    delivered(&canvas, 0x0f, 0, 0); /* WM_PAINT */
    delivered(&canvas, 5, 0, 0x006400ac); /* WM_SIZE */
    delivered(&frame, 5, 2, 0x02d00556); /* WM_SIZE, SIZE_MAXIMIZED */
    delivered(&frame, 0x100, 0x22, 0x00510001); /* Page Down */
    delivered(&frame, WM_CHAR_ID, '+', 1);
    delivered(&frame, 0x020a, 0xff880000u, 0x012cffec); /* Down one wheel notch. */
    delivered(&canvas, 0x0201, 1, 0x0014000a); /* Left mouse button. */
    delivered(&canvas, 0x020a, 0x00780008, 0x00960064); /* Ctrl+wheel. */
    delivered(&frame, WM_COMMAND_ID, 430, 0);
    delivered(&frame, WM_CLOSE_ID, 0, 0);
#ifdef _WIN32
    native_toolbar(&frame, &orphan);
    native_popup(&frame);
#endif
    rejected(&frame, WM_COMMAND_ID, 430, 1);
    rejected(&frame, 5, 5, 0x02d00556);
    rejected(&frame, 0x100, 0x22, 0);
    rejected(&canvas, 0x0115, 0, 1); /* Native scrollbar HWND needs translation. */
    rejected(&canvas, 0x0240, 1, 1); /* WM_TOUCH carries a native handle. */
    rejected(&canvas, 0x0f, 1, 0);
    rejected(&canvas, 0x0f, 0, 1);
    rejected(&orphan, 0x0f, 0, 0);
    assert(r86_window_host_destroy(&orphan));
    assert(r86_window_host_destroy(&frame));
    assert(r86_window_host_unregister(&frame_class));
    assert(r86_window_host_unregister(&canvas_class));
}

int main(void)
{
    R86WindowHostClass editor_class = {0};
    const char *const names[] = {"Notepad2", "Notepad2U", "Notepad2B", "Notepad2UB"};
    register_class(&editor_class, "Scintilla");
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i)
        exercise_main(names[i], &editor_class);
    wrong_classes(&editor_class);
    viewer_input();
    assert(r86_window_host_unregister(&editor_class));
    puts("PASS: routed scalar Notepad2 and Scintilla input on owned, ready windows");
    return 0;
}
