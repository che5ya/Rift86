/* Drive the pinned SumatraPDF viewer through its Windows UI. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include "sumatra_desktop.h"

enum { OPEN_MS = 45000, CLOSE_NOTICE_MS = 5000, CLOSE_MS = 45000, MESSAGE_MS = 10000 };
enum { NEXT_PAGE = 430, FIRST_PAGE = 432, LAST_PAGE = 433, ZOOM_200 = 448, ZOOM_IN = 3012 };

typedef struct {
    HANDLE process;
    DWORD pid;
    HWND frame, canvas;
    ULONGLONG canvas_seen;
    const wchar_t *document;
} Viewer;

typedef struct {
    unsigned red, green, blue;
} Marks;

static int launch(Viewer *viewer, const wchar_t *runner, const wchar_t *guest,
                  const wchar_t *pdf, int desktop)
{
    const wchar_t args[] = L"-appdata settings -lang en -page 1 "
                           L"-view \"single page\" -zoom 100";
    const wchar_t *permissions = desktop ? L"" : L"-restrict ";
    wchar_t line[32768];
    int len = runner
        ? swprintf(line, ARRAYSIZE(line), L"\"%ls\" --trace --process \"%ls\" %ls%ls \"%ls\"",
                   runner, guest, permissions, args, pdf)
        : swprintf(line, ARRAYSIZE(line), L"\"%ls\" %ls%ls \"%ls\"", guest, permissions, args, pdf);
    STARTUPINFOW startup = {0};
    PROCESS_INFORMATION child = {0};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    if (len <= 0 || !CreateProcessW(runner ? runner : guest, line, NULL, NULL, TRUE,
                                    0, NULL, NULL, &startup, &child)) {
        printf("CreateProcessW failed, Win32 error %lu\n", (unsigned long)GetLastError());
        return 0;
    }
    CloseHandle(child.hThread);
    *viewer = (Viewer){.process = child.hProcess, .pid = child.dwProcessId};
    printf("Launched %s PID %lu\n", runner ? "Rift86" : "native x86",
           (unsigned long)viewer->pid);
    return 1;
}

static int is_class(HWND window, const wchar_t *expected)
{
    wchar_t name[40];
    return GetClassNameW(window, name, ARRAYSIZE(name)) && !wcscmp(name, expected);
}

static BOOL CALLBACK find_frame(HWND window, LPARAM data)
{
    Viewer *viewer = (Viewer *)data;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != viewer->pid || !IsWindowVisible(window) ||
        !is_class(window, L"SUMATRA_PDF_FRAME")) return TRUE;
    if (viewer->document) {
        wchar_t title[MAX_PATH];
        if (!GetWindowTextW(window, title, ARRAYSIZE(title)) || !wcsstr(title, viewer->document))
            return TRUE;
    }
    viewer->frame = window;
    viewer->canvas = FindWindowExW(window, NULL, L"SUMATRA_PDF_CANVAS", NULL);
    return FALSE;
}

static int send(HWND window, UINT id, WPARAM arg, LPARAM value)
{
    DWORD_PTR result;
    return window && SendMessageTimeoutW(window, id, arg, value,
                SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, MESSAGE_MS, &result);
}

static void count_marks(Marks *marks, const uint32_t *pixels, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        unsigned r = (pixels[i] >> 16) & 255;
        unsigned g = (pixels[i] >> 8) & 255;
        unsigned b = pixels[i] & 255;
        marks->red += r >= 200 && g <= 45 && b <= 45;
        marks->green += g >= 150 && r <= 45 && b <= 45;
        marks->blue += b >= 200 && r <= 45 && g <= 45;
    }
}

static Marks read_canvas(HWND canvas)
{
    RECT rect;
    Marks marks = {0};
    if (!GetClientRect(canvas, &rect) || rect.right <= 0 || rect.bottom <= 0 ||
        rect.right > 8192 || rect.bottom > 8192) return marks;
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = rect.right;
    info.bmiHeader.biHeight = -rect.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *pixels = NULL;
    HDC screen = GetDC(canvas);
    if (!screen) return marks;
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP bitmap = memory ? CreateDIBSection(memory, &info, DIB_RGB_COLORS, &pixels, NULL, 0) : NULL;
    HGDIOBJ saved = bitmap ? SelectObject(memory, bitmap) : NULL;
    if (saved && saved != HGDI_ERROR) {
        if (BitBlt(memory, 0, 0, rect.right, rect.bottom, screen, 0, 0, SRCCOPY) && GdiFlush())
            count_marks(&marks, pixels, (size_t)rect.right * rect.bottom);
        SelectObject(memory, saved);
    }
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
    ReleaseDC(canvas, screen);
    return marks;
}

static void report_marks(Marks marks)
{
    printf("Canvas pixels red=%u green=%u blue=%u\n", marks.red, marks.green, marks.blue);
}

static unsigned wait_for_page(Viewer *viewer, unsigned page, unsigned minimum)
{
    ULONGLONG start = GetTickCount64();
    Marks seen = {0};
    while (WaitForSingleObject(viewer->process, 0) == WAIT_TIMEOUT &&
           GetTickCount64() - start < OPEN_MS) {
        if (!viewer->canvas) {
            EnumWindows(find_frame, (LPARAM)viewer);
            if (viewer->canvas) {
                viewer->canvas_seen = GetTickCount64();
                SetWindowPos(viewer->frame, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            }
        }
        if (viewer->canvas) {
            seen = read_canvas(viewer->canvas);
            unsigned colors[] = {seen.red, seen.green, seen.blue};
            if (colors[page - 1] >= minimum && colors[page % 3] < 64 &&
                colors[(page + 1) % 3] < 64) {
                report_marks(seen);
                return colors[page - 1];
            }
        }
        Sleep(250);
    }
    report_marks(seen);
    DWORD code;
    if (GetExitCodeProcess(viewer->process, &code) && code != STILL_ACTIVE)
        printf("Viewer exited before rendering page %u, code %lu\n", page, (unsigned long)code);
    else
        printf("Timed out waiting for page %u with at least %u matching pixels\n", page, minimum);
    return 0;
}

static int resize_viewer(const Viewer *viewer)
{
    RECT before, frame = {0}, canvas = {0};
    if (!GetClientRect(viewer->canvas, &before) || !ShowWindowAsync(viewer->frame, SW_MAXIMIZE)) return 0;
    ULONGLONG start = GetTickCount64();
    do {
        if (!GetClientRect(viewer->frame, &frame) || !GetClientRect(viewer->canvas, &canvas)) return 0;
        if (IsZoomed(viewer->frame) && canvas.right >= frame.right - 32 &&
            canvas.bottom >= frame.bottom - 160 && canvas.right > before.right)
            break;
        Sleep(100);
    } while (GetTickCount64() - start < OPEN_MS && WaitForSingleObject(viewer->process, 0) == WAIT_TIMEOUT);
    printf("Resize: before=%ldx%ld frame=%ldx%ld canvas=%ldx%ld\n",
           before.right, before.bottom, frame.right, frame.bottom, canvas.right, canvas.bottom);
    return IsZoomed(viewer->frame) && canvas.right >= frame.right - 32 &&
           canvas.bottom >= frame.bottom - 160 && canvas.right > before.right;
}

static BOOL CALLBACK report_toolbar(HWND hwnd, LPARAM data)
{
    if (is_class(hwnd, REBARCLASSNAMEW)) {
        RECT size = {0};
        DWORD_PTR bands = 0;
        GetClientRect(hwnd, &size);
        SendMessageTimeoutW(hwnd, RB_GETBANDCOUNT, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, MESSAGE_MS, &bands);
        printf("Rebar: size=%ldx%ld bands=%lu\n", size.right, size.bottom, (unsigned long)bands);
        return TRUE;
    }
    if (!is_class(hwnd, TOOLBARCLASSNAMEW)) return TRUE;
    BOOL *found = (BOOL *)data;
    RECT size = {0};
    GetClientRect(hwnd, &size);
    DWORD_PTR buttons = 0, button_size = 0, images = 0;
    SendMessageTimeoutW(hwnd, TB_BUTTONCOUNT, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, MESSAGE_MS, &buttons);
    SendMessageTimeoutW(hwnd, TB_GETBUTTONSIZE, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, MESSAGE_MS, &button_size);
    SendMessageTimeoutW(hwnd, TB_GETIMAGELIST, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, MESSAGE_MS, &images);
    BOOL visible = IsWindowVisible(hwnd);
    printf("Toolbar: visible=%d size=%ldx%ld buttons=%lu button-size=%ux%u in-rebar=%d image-list=%d\n", visible != 0,
           size.right, size.bottom, (unsigned long)buttons, LOWORD(button_size), HIWORD(button_size),
           is_class(GetParent(hwnd), REBARCLASSNAMEW), images != 0);
    if (visible && buttons && images && size.right >= 48 && size.bottom >= 16) *found = TRUE;
    return TRUE;
}

static int request_close(const Viewer *viewer)
{
    DWORD owner = 0;
    if (!viewer->frame || !GetWindowThreadProcessId(viewer->frame, &owner) || owner != viewer->pid) {
        printf("Close request: no frame owned by test PID %lu\n", (unsigned long)viewer->pid);
        return 0;
    }
    if (!PostMessageW(viewer->frame, WM_CLOSE, 0, 0)) {
        printf("Close request: PostMessageW failed, Win32 error %lu\n", (unsigned long)GetLastError());
        return 0;
    }
    printf("Close request: posted to test PID %lu\n", (unsigned long)viewer->pid);
    return 1;
}

static int close_document_window(const Viewer *viewer)
{
    if (!request_close(viewer)) return 0;
    ULONGLONG start = GetTickCount64();
    while (IsWindow(viewer->frame) && GetTickCount64() - start < CLOSE_MS) Sleep(100);
    return !IsWindow(viewer->frame);
}

static ULONGLONG time_ticks(FILETIME time)
{
    return (ULONGLONG)time.dwHighDateTime << 32 | time.dwLowDateTime;
}

static int cpu_time(HANDLE process, ULONGLONG *kernel, ULONGLONG *user)
{
    FILETIME created, finished, k, u;
    if (!GetProcessTimes(process, &created, &finished, &k, &u)) return 0;
    *kernel = time_ticks(k);
    *user = time_ticks(u);
    return 1;
}

static void report_cpu_time(HANDLE process)
{
    ULONGLONG kernel, user;
    if (cpu_time(process, &kernel, &user))
        printf("Process CPU time: user_ms=%llu kernel_ms=%llu\n", user / 10000, kernel / 10000);
}

static int close_viewer(Viewer *viewer)
{
    if (!viewer->process) return 0;
    ULONGLONG start = GetTickCount64();
    DWORD wait = WaitForSingleObject(viewer->process, 0);
    if (wait == WAIT_TIMEOUT) {
        int requested = request_close(viewer);
        wait = WaitForSingleObject(viewer->process, CLOSE_NOTICE_MS);
        if (wait == WAIT_TIMEOUT && requested) {
            printf("Close pending after %lu ms, frame visible=%d\n",
                   (unsigned long)(GetTickCount64() - start), IsWindowVisible(viewer->frame) != 0);
            ULONGLONG elapsed = GetTickCount64() - start;
            wait = WaitForSingleObject(viewer->process, elapsed < CLOSE_MS ? CLOSE_MS - (DWORD)elapsed : 0);
        }
    }
    DWORD code = STILL_ACTIVE;
    if (wait != WAIT_OBJECT_0) {
        if (wait == WAIT_FAILED)
            printf("Close wait failed, Win32 error %lu\n", (unsigned long)GetLastError());
        printf("Close incomplete after %lu ms, stopping test PID %lu\n",
               (unsigned long)(GetTickCount64() - start), (unsigned long)viewer->pid);
        TerminateProcess(viewer->process, 125);
        WaitForSingleObject(viewer->process, CLOSE_NOTICE_MS);
    } else {
        if (GetExitCodeProcess(viewer->process, &code))
            printf("Viewer exit: %lu after %lu ms\n", (unsigned long)code, (unsigned long)(GetTickCount64() - start));
        else
            printf("Close exit query failed, Win32 error %lu\n", (unsigned long)GetLastError());
        report_cpu_time(viewer->process);
    }
    CloseHandle(viewer->process);
    *viewer = (Viewer){0};
    return wait == WAIT_OBJECT_0 && code == 0;
}

static void report_elapsed(const char *stage, ULONGLONG start)
{
    printf("Timing: stage=%s elapsed_ms=%llu\n", stage, GetTickCount64() - start);
}

static int open_page(Viewer *viewer, const wchar_t *runner, const wchar_t *guest, const char *stage, int desktop)
{
    ULONGLONG start = GetTickCount64();
    if (!launch(viewer, runner, guest, L"Rift86-pages.pdf", desktop)) return 0;
    ULONGLONG launched = GetTickCount64();
    if (!wait_for_page(viewer, 1, 64)) return 0;
    ULONGLONG drawn = GetTickCount64();
    printf("Timing: stage=%s elapsed_ms=%llu\n", stage, drawn - start);
    printf("Timing detail: stage=%s launch_ms=%llu frame_ms=%llu paint_ms=%llu\n", stage,
           launched - start, viewer->canvas_seen - launched, drawn - viewer->canvas_seen);
    return 1;
}

typedef struct {
    const char *stage;
    unsigned page, minimum;
    UINT message;
    WPARAM wparam;
    LPARAM lparam;
} PageAction;

static unsigned measure_page(Viewer *viewer, const PageAction *action)
{
    ULONGLONG old_kernel, old_user, kernel, user;
    int measured = cpu_time(viewer->process, &old_kernel, &old_user);
    ULONGLONG start = GetTickCount64();
    if (!send(viewer->frame, action->message, action->wparam, action->lparam)) return 0;
    ULONGLONG handled = GetTickCount64();
    unsigned marks = wait_for_page(viewer, action->page, action->minimum);
    if (!marks) return 0;
    ULONGLONG drawn = GetTickCount64();
    printf("Timing: stage=%s elapsed_ms=%llu\n", action->stage, drawn - start);
    printf("Timing detail: stage=%s command_ms=%llu paint_ms=%llu", action->stage,
           handled - start, drawn - handled);
    if (measured && cpu_time(viewer->process, &kernel, &user))
        printf(" user_ms=%llu kernel_ms=%llu", (user - old_user) / 10000, (kernel - old_kernel) / 10000);
    putchar('\n');
    return marks;
}

static int workflow(const wchar_t *runner, const wchar_t *guest)
{
    static const char *const steps[] = {
        "open", "resize", "page-count", "page-2", "keyboard-zoom", "zoom", "page-3", "close", "reopen"
    };
    Viewer v = {0};
    unsigned completed = 0;
    if (!open_page(&v, runner, guest, "open", 0)) goto blocked;
    puts("[open] PASS");
    ++completed;
    ULONGLONG start = GetTickCount64();
    if (!resize_viewer(&v) || !wait_for_page(&v, 1, 64)) goto blocked;
    report_elapsed("resize", start);
    puts("[resize] PASS");
    ++completed;
    BOOL toolbar = FALSE;
    EnumChildWindows(v.frame, report_toolbar, (LPARAM)&toolbar);
    puts(toolbar ? "[toolbar] PASS" : "[toolbar] FAIL");
    if (!send(v.frame, WM_COMMAND, LAST_PAGE, 0) || !wait_for_page(&v, 3, 64)) goto blocked;
    puts("[page-count] PASS (3)");
    ++completed;
    if (!send(v.frame, WM_COMMAND, FIRST_PAGE, 0) || !wait_for_page(&v, 1, 64)) goto blocked;
    unsigned baseline = measure_page(&v, &(PageAction){"page-2", 2, 64, WM_KEYDOWN, VK_NEXT, 0x01510001});
    if (!baseline) goto blocked;
    puts("[page-2] PASS (Page Down)");
    ++completed;
    if (!send(v.frame, WM_CHAR, '+', 1) || !wait_for_page(&v, 2, baseline + baseline / 4)) goto blocked;
    puts("[keyboard-zoom] PASS (+)");
    ++completed;
    if (!measure_page(&v, &(PageAction){"zoom", 2, baseline * 3, WM_COMMAND, ZOOM_200, 0})) goto blocked;
    puts("[zoom] PASS (200%)");
    ++completed;
    if (!measure_page(&v, &(PageAction){"page-3", 3, 64, WM_COMMAND, NEXT_PAGE, 0}))
        goto blocked;
    puts("[page-3] PASS");
    ++completed;
    if (!close_viewer(&v)) goto blocked;
    puts("[close] PASS");
    ++completed;
    if (!open_page(&v, runner, guest, "reopen", 0)) goto blocked;
    if (!close_viewer(&v)) goto blocked;
    puts("[reopen] PASS");
    if (!toolbar) {
        puts("SumatraPDF viewer: BLOCKED");
        return 2;
    }
    puts("SumatraPDF viewer: PASS");
    return 0;

blocked:
    printf("[%s] BLOCKED\n", steps[completed]);
    close_viewer(&v);
    while (++completed < ARRAYSIZE(steps)) printf("[%s] SKIPPED\n", steps[completed]);
    puts("SumatraPDF viewer: BLOCKED");
    return 2;
}

static int desktop_workflow(const wchar_t *runner, const wchar_t *guest)
{
    Viewer v = {0};
    const char *stage = "desktop-open";
    if (!open_page(&v, runner, guest, "open", 1)) goto blocked;
    puts("[desktop-open] PASS");
    stage = "file-menu";
    if (!sumatra_file_menu(v.frame)) goto blocked;
    puts("[file-menu] PASS (opened by the File access key)");
    stage = "toolbar-open-enabled";
    if (!sumatra_toolbar_button(v.frame, SUMATRA_OPEN, L"Open", 0)) goto blocked;
    puts("[toolbar-open-enabled] PASS");
    stage = "toolbar-next-page";
    if (!sumatra_toolbar_button(v.frame, NEXT_PAGE, L"Next Page", 1)) goto blocked;
    unsigned baseline = wait_for_page(&v, 2, 64);
    if (!baseline) goto blocked;
    puts("[toolbar-next-page] PASS (page 2 rendered)");
    stage = "toolbar-zoom-in";
    if (!sumatra_toolbar_button(v.frame, ZOOM_IN, L"Zoom In", 1) ||
        !wait_for_page(&v, 2, baseline + baseline / 4)) goto blocked;
    puts("[toolbar-zoom-in] PASS (page 2 enlarged)");
    stage = "file-open-dialog";
    if (!sumatra_cancel_file_open(v.frame)) goto blocked;
    puts("[file-open-dialog] PASS (opened from File, then cancelled)");
    stage = "file-open-selected";
    const wchar_t *filename = L"Rift86-opened.pdf";
    Viewer opened = {.process = v.process, .pid = v.pid, .document = filename};
    if (!sumatra_open_from_toolbar(v.frame, filename) || !wait_for_page(&opened, 3, 64)) goto blocked;
    puts("[file-open-selected] PASS (toolbar Open rendered the second document's blue marker)");
    stage = "file-close-selected";
    if (opened.frame == v.frame || !close_document_window(&opened) || !wait_for_page(&v, 2, 64))
        goto blocked;
    puts("[file-close-selected] PASS (original document still displays page 2)");
    stage = "desktop-close";
    if (!close_viewer(&v)) goto blocked;
    puts("[desktop-close] PASS");
    return 0;

blocked:
    printf("[%s] BLOCKED\n", stage);
    close_viewer(&v);
    return 2;
}

static int settings_workflow(const wchar_t *runner, const wchar_t *guest)
{
    Viewer v = {0};
    const char *stage = "settings-open";
    if (!open_page(&v, runner, guest, "open", 1)) goto blocked;
    stage = "settings-options";
    if (!sumatra_check_options(v.frame)) goto blocked;
    puts("[settings-options] PASS (opened, cancelled, applied and verified)");
    stage = "settings-close";
    if (!close_viewer(&v)) goto blocked;
    puts("[settings-close] PASS");
    return 0;

blocked:
    printf("[%s] BLOCKED\n", stage);
    close_viewer(&v);
    return 2;
}

int wmain(int argc, wchar_t **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    int desktop = argc > 1 && !wcscmp(argv[1], L"--desktop");
    int options = argc > 1 && !wcscmp(argv[1], L"--options");
    if (desktop || options) { --argc; ++argv; }
    int (*trial)(const wchar_t *, const wchar_t *) =
        options ? settings_workflow : desktop ? desktop_workflow : workflow;
    HRESULT com = desktop ? CoInitializeEx(NULL, COINIT_APARTMENTTHREADED) : S_FALSE;
    if (FAILED(com)) return 1;
    int result = 1;
#if !defined(_M_ARM) && !defined(__arm__) && !defined(_M_ARM64) && !defined(__aarch64__)
    if (argc == 3 && !wcscmp(argv[1], L"--native"))
        result = trial(NULL, argv[2]);
    else
#endif
    if (argc == 4 && !wcscmp(argv[1], L"--rift86"))
        result = trial(argv[2], argv[3]);
    else
        fputs("Usage: sumatra-driver.exe [--desktop | --options] (--native SUMATRAPDF.exe | --rift86 RUNNER.exe SUMATRAPDF.exe)\n", stderr);
    if (desktop) CoUninitialize();
    return result;
}
