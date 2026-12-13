/* Exercise the viewer's desktop controls through their native window procedures. */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <dlgs.h>
#include <oleacc.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include "sumatra_desktop.h"

enum { INPUT_WAIT_MS = 10000 };

static int click_toolbar(HWND toolbar, const RECT *button, UINT command)
{
    POINT point = {(button->left + button->right) / 2, (button->top + button->bottom) / 2};
    RECT client;
    if (!ScreenToClient(toolbar, &point) || !GetClientRect(toolbar, &client) || !PtInRect(&client, point))
        return 0;
    LPARAM coords = MAKELPARAM(point.x, point.y);
    /* Open runs a modal loop. The driver must be free to operate its dialog. */
    if (command == SUMATRA_OPEN)
        return PostMessageW(toolbar, WM_LBUTTONDOWN, MK_LBUTTON, coords) &&
               PostMessageW(toolbar, WM_LBUTTONUP, 0, coords);
    UINT flags = SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT;
    DWORD_PTR result;
    if (!SendMessageTimeoutW(toolbar, WM_LBUTTONDOWN, MK_LBUTTON, coords, flags, INPUT_WAIT_MS, &result))
        return 0;
    return SendMessageTimeoutW(toolbar, WM_LBUTTONUP, 0, coords, flags, INPUT_WAIT_MS, &result) != 0;
}

static int menu_active(HWND frame, BOOL expect_open)
{
    DWORD thread = GetWindowThreadProcessId(frame, NULL);
    ULONGLONG start = GetTickCount64();
    GUITHREADINFO gui = {.cbSize = sizeof gui};
    do {
        if (!GetGUIThreadInfo(thread, &gui)) break;
        BOOL open = (gui.flags & GUI_INMENUMODE) != 0;
        if (open == expect_open && (!open || gui.hwndMenuOwner == frame)) return 1;
        Sleep(50);
    } while (GetTickCount64() - start < INPUT_WAIT_MS);
    printf("File menu: expected-open=%d observed-flags=0x%lx owner-matches=%d\n",
           expect_open != 0, (unsigned long)gui.flags, gui.hwndMenuOwner == frame);
    return 0;
}

static int press_key(HWND frame, WPARAM key)
{
    return PostMessageW(frame, WM_KEYDOWN, key, 1) &&
           PostMessageW(frame, WM_KEYUP, key, (LPARAM)(int32_t)0xc0000001u);
}

static HMENU open_file_menu(HWND frame)
{
    HMENU bar = GetMenu(frame);
    int count = bar ? GetMenuItemCount(bar) : -1;
    HMENU file = count > 0 ? GetSubMenu(bar, 0) : NULL;
    wchar_t title[32] = {0};
    if (bar) GetMenuStringW(bar, 0, title, ARRAYSIZE(title), MF_BYPOSITION);
    MENUBARINFO info = {.cbSize = sizeof info};
    int visible = GetMenuBarInfo(frame, OBJID_MENU, 1, &info) && !IsRectEmpty(&info.rcBar);
    printf("File menu: menu-bar items=%d first=\"%ls\" visible=%d\n", count, title, visible);
    if (count < 2 || !file || wcscmp(title[0] == L'&' ? title + 1 : title, L"File") || !visible)
        return NULL;
    SetForegroundWindow(frame);
    /* Ask USER32 to open the same menu the File access key opens. */
    if (!PostMessageW(frame, WM_SYSCOMMAND, SC_KEYMENU, L'f') || !menu_active(frame, TRUE)) return NULL;
    return file;
}

int sumatra_file_menu(HWND frame)
{
    HMENU file = open_file_menu(frame);
    if (!file) return 0;
    UINT state = GetMenuState(file, SUMATRA_OPEN, MF_BYCOMMAND);
    BOOL enabled = state != UINT_MAX && !(state & (MF_GRAYED | MF_DISABLED));
    printf("File menu: open-enabled=%d\n", enabled != 0);
    DWORD_PTR value;
    int cancelled = SendMessageTimeoutW(frame, WM_CANCELMODE, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                        INPUT_WAIT_MS, &value) != 0;
    return cancelled && menu_active(frame, FALSE) && enabled;
}

typedef struct { HWND owner, dialog; } OwnedDialog;

static BOOL CALLBACK find_dialog(HWND window, LPARAM param)
{
    OwnedDialog *found = (OwnedDialog *)param;
    if (GetWindow(window, GW_OWNER) != found->owner || !IsWindowVisible(window)) return TRUE;
    wchar_t cls[16];
    if (!GetClassNameW(window, cls, ARRAYSIZE(cls)) || wcscmp(cls, L"#32770")) return TRUE;
    found->dialog = window;
    return FALSE;
}

static HWND wait_for_dialog(HWND frame)
{
    ULONGLONG start = GetTickCount64();
    OwnedDialog found = {.owner = frame};
    do {
        EnumWindows(find_dialog, (LPARAM)&found);
        if (found.dialog || !IsWindow(frame)) return found.dialog;
        Sleep(100);
    } while (GetTickCount64() - start < INPUT_WAIT_MS);
    return NULL;
}

static BOOL CALLBACK find_filename_edit(HWND child, LPARAM param)
{
    HWND *edit = (HWND *)param;
    wchar_t name[16];
    if (!IsWindowVisible(child) || !GetClassNameW(child, name, ARRAYSIZE(name)) || wcscmp(name, L"Edit"))
        return TRUE;
    if (GetDlgCtrlID(child) != edt1 && GetDlgCtrlID(GetParent(child)) != cmb13 &&
        GetDlgCtrlID(GetParent(GetParent(child))) != cmb13)
        return TRUE;
    *edit = child;
    return FALSE;
}

static int enter_filename(HWND dialog, const wchar_t *filename)
{
    wchar_t path[MAX_PATH];
    DWORD length = GetFullPathNameW(filename, ARRAYSIZE(path), path, NULL);
    if (!length || length >= ARRAYSIZE(path) || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
        return 0;
    HWND edit = NULL;
    EnumChildWindows(dialog, find_filename_edit, (LPARAM)&edit);
    if (!edit) {
        GUITHREADINFO gui = {.cbSize = sizeof gui};
        wchar_t name[16];
        if (GetGUIThreadInfo(GetWindowThreadProcessId(dialog, NULL), &gui) &&
            IsChild(dialog, gui.hwndFocus) && GetClassNameW(gui.hwndFocus, name, ARRAYSIZE(name)) &&
            !wcscmp(name, L"Edit"))
            edit = gui.hwndFocus;
    }
    DWORD_PTR result;
    return edit && SendMessageTimeoutW(edit, WM_SETTEXT, 0, (LPARAM)path,
                                       SMTO_ABORTIFHUNG | SMTO_BLOCK, INPUT_WAIT_MS, &result) && result;
}

static int dismiss_dialog(HWND frame, HWND dialog, UINT command)
{
    if (!PostMessageW(dialog, WM_COMMAND, command, 0)) return 0;
    ULONGLONG start = GetTickCount64();
    do {
        if ((!IsWindow(dialog) || !IsWindowVisible(dialog)) && IsWindowEnabled(frame)) return 1;
        Sleep(100);
    } while (GetTickCount64() - start < INPUT_WAIT_MS);
    return 0;
}

static int finish_open_dialog(HWND frame, const wchar_t *filename)
{
    HWND dialog = wait_for_dialog(frame);
    if (!dialog) {
        puts("File dialog: no visible dialog owned by the viewer");
        return 0;
    }
    if (filename && !enter_filename(dialog, filename)) {
        printf("File dialog: unable to enter %ls\n", filename);
        PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
        return 0;
    }
    return dismiss_dialog(frame, dialog, filename ? IDOK : IDCANCEL);
}

int sumatra_cancel_file_open(HWND frame)
{
    HMENU file = open_file_menu(frame);
    return file && GetMenuItemID(file, 0) == SUMATRA_OPEN && press_key(frame, VK_RETURN) &&
           finish_open_dialog(frame, NULL);
}

static BOOL CALLBACK find_toolbar(HWND hwnd, LPARAM param)
{
    wchar_t name[40];
    if (!IsWindowVisible(hwnd) || !GetClassNameW(hwnd, name, ARRAYSIZE(name)) ||
        wcscmp(name, TOOLBARCLASSNAMEW)) return TRUE;
    *(HWND *)param = hwnd;
    return FALSE;
}

static int enabled_button(HWND toolbar, UINT command)
{
    DWORD_PTR enabled = 0, hidden = 0;
    UINT flags = SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT;
    return SendMessageTimeoutW(toolbar, TB_ISBUTTONENABLED, command, 0, flags, INPUT_WAIT_MS, &enabled) && enabled &&
           SendMessageTimeoutW(toolbar, TB_ISBUTTONHIDDEN, command, 0, flags, INPUT_WAIT_MS, &hidden) && !hidden;
}

static int button_rect(IAccessible *object, const wchar_t *label, RECT *rect)
{
    long count = 0;
    if (FAILED(IAccessible_get_accChildCount(object, &count))) return 0;
    for (long i = 1; i <= count; ++i) {
        VARIANT child;
        V_VT(&child) = VT_I4;
        V_I4(&child) = i;
        BSTR name = NULL;
        HRESULT read = IAccessible_get_accName(object, child, &name);
        int match = SUCCEEDED(read) && name && !wcscmp(name, label);
        SysFreeString(name);
        if (!match) continue;
        long x, y, width, height;
        if (FAILED(IAccessible_accLocation(object, &x, &y, &width, &height, child))) return 0;
        *rect = (RECT){x, y, x + width, y + height};
        return width > 0 && height > 0;
    }
    return 0;
}

int sumatra_toolbar_button(HWND frame, UINT command, const wchar_t *label, int click)
{
    HWND toolbar = NULL;
    EnumChildWindows(frame, find_toolbar, (LPARAM)&toolbar);
    int enabled = toolbar && enabled_button(toolbar, command);
    printf("Toolbar button: command=%u enabled=%d\n", command, enabled);
    if (!enabled || !click) return enabled;
    IAccessible *object = NULL;
    /* IID_IAccessible, declared here so the ARM32 driver needs no UUID library. */
    static const IID iid = {0x618736e0, 0x3c3d, 0x11cf, {0x81,0x0c,0,0xaa,0,0x38,0x9b,0x71}};
    if (FAILED(AccessibleObjectFromWindow(toolbar, OBJID_CLIENT, &iid, (void **)&object))) return 0;
    RECT rect;
    int found = button_rect(object, label, &rect);
    IAccessible_Release(object);
    if (!found) printf("Toolbar button: command=%u accessible rectangle missing\n", command);
    return found && click_toolbar(toolbar, &rect, command);
}

int sumatra_open_from_toolbar(HWND frame, const wchar_t *filename)
{
    return sumatra_toolbar_button(frame, SUMATRA_OPEN, L"Open", 1) &&
           finish_open_dialog(frame, filename);
}

enum { SUMATRA_OPTIONS = 552, DEFAULT_LAYOUT = 1023, DEFAULT_ZOOM = 1025 };

static HWND open_options(HWND frame)
{
    if (!PostMessageW(frame, WM_COMMAND, SUMATRA_OPTIONS, 0)) return NULL;
    HWND dialog = wait_for_dialog(frame);
    wchar_t title[80] = {0};
    ULONGLONG start = GetTickCount64();
    /* USER32 can show the resource caption before the guest changes it in WM_INITDIALOG. */
    while (dialog && IsWindow(dialog)) {
        GetWindowTextW(dialog, title, ARRAYSIZE(title));
        if (!wcscmp(title, L"SumatraPDF Options")) {
            printf("Options dialog: visible=1 title=\"%ls\"\n", title);
            return dialog;
        }
        if (GetTickCount64() - start >= INPUT_WAIT_MS) break;
        Sleep(100);
    }
    printf("Options dialog: initialization timed out, last title=\"%ls\"\n", title);
    if (dialog && IsWindow(dialog)) dismiss_dialog(frame, dialog, IDCANCEL);
    return NULL;
}

static int combo_value(HWND dialog, int id, UINT message, WPARAM selection)
{
    DWORD_PTR result;
    HWND combo = GetDlgItem(dialog, id);
    if (!combo || !SendMessageTimeoutW(combo, message, selection, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                                        INPUT_WAIT_MS, &result)) return -1;
    return (int)result;
}

int sumatra_check_options(HWND frame)
{
    HWND dialog = open_options(frame);
    if (!dialog) return 0;
    int layouts = combo_value(dialog, DEFAULT_LAYOUT, CB_GETCOUNT, 0);
    int zooms = combo_value(dialog, DEFAULT_ZOOM, CB_GETCOUNT, 0);
    int initial = combo_value(dialog, DEFAULT_ZOOM, CB_GETCURSEL, 0);
    int alternate = initial == 12 ? 11 : 12;  /* 125% and 100%. */
    printf("Options dialog: layouts=%d zooms=%d selected=%d\n", layouts, zooms, initial);
    int changed = layouts == 7 && zooms == 17 &&
                  combo_value(dialog, DEFAULT_ZOOM, CB_SETCURSEL, alternate) == alternate;
    if (!dismiss_dialog(frame, dialog, IDCANCEL) || !changed) return 0;

    dialog = open_options(frame);
    if (!dialog) return 0;
    int cancelled = combo_value(dialog, DEFAULT_ZOOM, CB_GETCURSEL, 0) == initial;
    changed = cancelled && combo_value(dialog, DEFAULT_ZOOM, CB_SETCURSEL, alternate) == alternate;
    if (!dismiss_dialog(frame, dialog, changed ? IDOK : IDCANCEL) || !changed) return 0;

    dialog = open_options(frame);
    if (!dialog) return 0;
    int selected = combo_value(dialog, DEFAULT_ZOOM, CB_GETCURSEL, 0);
    printf("Options dialog: after-apply=%d expected=%d\n", selected, alternate);
    return dismiss_dialog(frame, dialog, IDCANCEL) && selected == alternate;
}
