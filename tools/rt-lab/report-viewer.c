/* Read-only Win32 viewer for the two fixed reports exported by the NAS. */
#include <windows.h>
#include <shellapi.h>
#include <wchar.h>

enum {
    DEVICE_BUTTON = 1,
    CLOUD_BUTTON = 2,
    REPORT_READY = WM_APP + 1,
    REPORT_LIMIT = 16 * 1024
};

struct read_request {
    HWND window;
    wchar_t path[MAX_PATH];
    wchar_t text[2 * REPORT_LIMIT + 1];
};

static HWND report_box;
static wchar_t report_folder[MAX_PATH];
static BOOL reading;

static BOOL read_utf8(struct read_request *request)
{
    HANDLE file = CreateFileW(request->path, GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    char bytes[REPORT_LIMIT];
    LARGE_INTEGER size;
    DWORD count = 0;
    BOOL ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 &&
              size.QuadPart <= REPORT_LIMIT &&
              ReadFile(file, bytes, (DWORD)size.QuadPart, &count, NULL) &&
              count == (DWORD)size.QuadPart;
    CloseHandle(file);
    if (!ok) {
        return FALSE;
    }
    int skip = count >= 3 && (unsigned char)bytes[0] == 0xEF &&
               (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF ? 3 : 0;
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes + skip,
                                     (int)count - skip, request->text, REPORT_LIMIT);
    if (length == 0) {
        return FALSE;
    }
    int lines = 0;
    for (int i = 0; i < length; ++i) {
        if (request->text[i] == L'\n' && (i == 0 || request->text[i - 1] != L'\r')) {
            ++lines;
        }
    }
    int end = length + lines;
    request->text[end] = L'\0';
    for (int i = length - 1; i >= 0 && lines > 0; --i) {
        request->text[--end] = request->text[i];
        if (request->text[i] == L'\n' && (i == 0 || request->text[i - 1] != L'\r')) {
            request->text[--end] = L'\r';
            --lines;
        }
    }
    return TRUE;
}

static DWORD WINAPI read_report(void *parameter)
{
    struct read_request *request = parameter;
    if (!read_utf8(request)) {
        lstrcpyW(request->text,
                 L"Report unavailable. Check the NAS share and whether the report has been exported.");
    }
    if (!PostMessageW(request->window, REPORT_READY, 0, (LPARAM)request)) {
        HeapFree(GetProcessHeap(), 0, request);
    }
    return 0;
}

static void show_report(HWND window, const wchar_t *name)
{
    if (reading) {
        return;
    }
    struct read_request *request = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*request));
    if (!request) {
        SetWindowTextW(report_box, L"Out of memory.");
        return;
    }
    request->window = window;
    int length = swprintf(request->path, MAX_PATH, L"%ls\\%ls", report_folder, name);
    HANDLE worker = length >= 0 && length < MAX_PATH
        ? CreateThread(NULL, 0, read_report, request, 0, NULL) : NULL;
    if (!worker) {
        HeapFree(GetProcessHeap(), 0, request);
        SetWindowTextW(report_box, L"Could not open the report path.");
        return;
    }
    CloseHandle(worker);
    reading = TRUE;
    SetWindowTextW(report_box, L"Reading report...");
}

static HWND make_control(HWND window, const wchar_t *class_name, const wchar_t *text,
                         DWORD style, int id)
{
    HWND child = CreateWindowExW(0, class_name, text, WS_CHILD | WS_VISIBLE | style,
                                 0, 0, 0, 0, window, (HMENU)(INT_PTR)id, NULL, NULL);
    if (child) {
        SendMessageW(child, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    }
    return child;
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CREATE:
        if (!make_control(window, L"BUTTON", L"Surface RT result", WS_TABSTOP, DEVICE_BUTTON) ||
            !make_control(window, L"BUTTON", L"Codex Cloud tasks", WS_TABSTOP, CLOUD_BUTTON)) {
            return -1;
        }
        report_box = make_control(window, L"EDIT", L"Select a report to read it from the NAS.",
                                  WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL |
                                  WS_VSCROLL | WS_TABSTOP, 0);
        return report_box ? 0 : -1;
    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED) {
            return 0;
        }
        MoveWindow(GetDlgItem(window, DEVICE_BUTTON), 8, 8, 145, 32, TRUE);
        MoveWindow(GetDlgItem(window, CLOUD_BUTTON), 161, 8, 145, 32, TRUE);
        MoveWindow(report_box, 8, 48, LOWORD(lparam) - 16, HIWORD(lparam) - 56, TRUE);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lparam)->ptMinTrackSize = (POINT){340, 160};
        return 0;
    case WM_COMMAND:
        if (LOWORD(wparam) == DEVICE_BUTTON) {
            show_report(window, L"latest-device.json");
        } else if (LOWORD(wparam) == CLOUD_BUTTON) {
            show_report(window, L"cloud-tasks.json");
        }
        return 0;
    case REPORT_READY: {
        struct read_request *request = (void *)lparam;
        SetWindowTextW(report_box, request->text);
        HeapFree(GetProcessHeap(), 0, request);
        reading = FALSE;
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

static BOOL select_report_folder(void)
{
    int count;
    wchar_t **args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) {
        return FALSE;
    }
    BOOL ok = count == 2 && lstrlenW(args[1]) > 0 && lstrlenW(args[1]) < MAX_PATH - 24;
    if (ok) {
        lstrcpyW(report_folder, args[1]);
    }
    LocalFree(args);
    return ok;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, wchar_t *command, int show)
{
    (void)previous;
    (void)command;
    if (!select_report_folder()) {
        MessageBoxW(NULL, L"Usage: Rift86RtReports.exe \"\\\\NAS\\Rift86Reports\"\n"
                          L"Use the read-only reports share from the Rift86 setup guide.",
                    L"Rift86 test reports", MB_OK | MB_ICONINFORMATION);
        return 2;
    }
    WNDCLASSW window_class = {0};
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.lpszClassName = L"Rift86RtReports";
    window_class.hCursor = LoadCursorW(NULL, IDC_ARROW);
    window_class.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    if (!RegisterClassW(&window_class)) {
        return 1;
    }
    HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, window_class.lpszClassName,
                                  L"Rift86 test reports", WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 620, 420,
                                  NULL, NULL, instance, NULL);
    if (!window) {
        return 1;
    }
    ShowWindow(window, show);
    MSG message;
    int state;
    while ((state = GetMessageW(&message, NULL, 0, 0)) > 0) {
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return state == 0 ? 0 : 1;
}
