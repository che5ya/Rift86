/* Exercise the viewer's desktop controls with native mouse input. */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <oleacc.h>
#include <stdio.h>
#include <wchar.h>
#include "sumatra_desktop.h"

enum { INPUT_WAIT_MS = 5000 };

static int click_area(HWND frame, long left, long top, long width, long height)
{
    if (width <= 0 || height <= 0) return 0;
    POINT point = {left + width / 2, top + height / 2};
    SetForegroundWindow(frame);
    HWND hit = WindowFromPoint(point);
    if (hit != frame && !IsChild(frame, hit)) return 0;
    if (!SetCursorPos(point.x, point.y)) return 0;
    INPUT mouse[2] = {{.type = INPUT_MOUSE, .mi = {.dwFlags = MOUSEEVENTF_LEFTDOWN}},
                      {.type = INPUT_MOUSE, .mi = {.dwFlags = MOUSEEVENTF_LEFTUP}}};
    return SendInput(ARRAYSIZE(mouse), mouse, sizeof mouse[0]) == ARRAYSIZE(mouse);
}

static int menu_active(HWND frame, BOOL expect_open)
{
    DWORD thread = GetWindowThreadProcessId(frame, NULL);
    ULONGLONG start = GetTickCount64();
    do {
        GUITHREADINFO gui = {.cbSize = sizeof gui};
        if (!GetGUIThreadInfo(thread, &gui)) return 0;
        BOOL open = (gui.flags & GUI_INMENUMODE) != 0;
        if (open == expect_open) return !open || gui.hwndMenuOwner == frame;
        Sleep(50);
    } while (GetTickCount64() - start < INPUT_WAIT_MS);
    return 0;
}

static int dismiss_menu(void)
{
    INPUT keys[2] = {{.type = INPUT_KEYBOARD, .ki = {.wVk = VK_ESCAPE}},
                     {.type = INPUT_KEYBOARD, .ki = {.wVk = VK_ESCAPE, .dwFlags = KEYEVENTF_KEYUP}}};
    return SendInput(ARRAYSIZE(keys), keys, sizeof keys[0]) == ARRAYSIZE(keys);
}

int sumatra_file_menu(HWND frame)
{
    HMENU bar = GetMenu(frame);
    int count = bar ? GetMenuItemCount(bar) : -1;
    HMENU file = count > 0 ? GetSubMenu(bar, 0) : NULL;
    UINT state = file ? GetMenuState(file, SUMATRA_OPEN, MF_BYCOMMAND) : UINT_MAX;
    wchar_t title[32] = {0};
    if (bar) GetMenuStringW(bar, 0, title, ARRAYSIZE(title), MF_BYPOSITION);
    BOOL enabled = state != UINT_MAX && !(state & (MF_GRAYED | MF_DISABLED));
    printf("File menu: items=%d open-enabled=%d\n", count, enabled != 0);
    RECT rect;
    if (count < 2 || !enabled || wcscmp(title[0] == L'&' ? title + 1 : title, L"File") ||
        !GetMenuItemRect(frame, bar, 0, &rect) ||
        !click_area(frame, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top) ||
        !menu_active(frame, TRUE)) return 0;
    return dismiss_menu() && menu_active(frame, FALSE);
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
    return found && click_area(frame, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
}
