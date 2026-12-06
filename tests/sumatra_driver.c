/* Drive the pinned SumatraPDF viewer through its Windows UI. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>

enum { OPEN_MS = 45000, CLOSE_MS = 5000, MESSAGE_MS = 1000 };
enum { NEXT_PAGE = 430, ZOOM_200 = 448 };

typedef struct {
    HANDLE process;
    DWORD pid;
    HWND frame, canvas, toolbar;
} Viewer;

typedef struct {
    unsigned red, green, blue;
} Marks;

static int launch(Viewer *viewer, const wchar_t *runner, const wchar_t *guest,
                  const wchar_t *pdf)
{
    const wchar_t args[] = L"-restrict -appdata settings -lang en -page 1 "
                           L"-view \"single page\" -zoom 100";
    wchar_t line[32768];
    int len = runner
        ? swprintf(line, ARRAYSIZE(line), L"\"%ls\" --trace --process \"%ls\" %ls \"%ls\"",
                   runner, guest, args, pdf)
        : swprintf(line, ARRAYSIZE(line), L"\"%ls\" %ls \"%ls\"", guest, args, pdf);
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
    *viewer = (Viewer){child.hProcess, child.dwProcessId, NULL, NULL, NULL};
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
    viewer->frame = window;
    viewer->canvas = FindWindowExW(window, NULL, L"SUMATRA_PDF_CANVAS", NULL);
    viewer->toolbar = FindWindowExW(window, NULL, TOOLBARCLASSNAMEW, NULL);
    return FALSE;
}

static int send(HWND window, UINT id, WPARAM arg, LPARAM value)
{
    DWORD_PTR result;
    return window && SendMessageTimeoutW(window, id, arg, value,
                SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, MESSAGE_MS, &result);
}

static int page_total(HWND toolbar)
{
    HWND label = NULL;
    while ((label = FindWindowExW(toolbar, label, L"Static", NULL))) {
        wchar_t text[32] = {0};
        /* WM_GETTEXT is a system message and Windows marshals the buffer. */
        if (send(label, WM_GETTEXT, ARRAYSIZE(text), (LPARAM)text) &&
            !wcscmp(text, L" / 3")) return 3;
    }
    return 0;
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

static unsigned wait_for_page(Viewer *viewer, unsigned page, unsigned minimum, int *total)
{
    ULONGLONG start = GetTickCount64();
    Marks seen = {0};
    while (WaitForSingleObject(viewer->process, 0) == WAIT_TIMEOUT &&
           GetTickCount64() - start < OPEN_MS) {
        if (!viewer->canvas || !viewer->toolbar) {
            EnumWindows(find_frame, (LPARAM)viewer);
            if (viewer->canvas && viewer->toolbar)
                SetWindowPos(viewer->frame, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
        if (viewer->canvas) {
            seen = read_canvas(viewer->canvas);
            unsigned colors[] = {seen.red, seen.green, seen.blue};
            if (colors[page - 1] >= minimum && colors[page % 3] < 64 &&
                colors[(page + 1) % 3] < 64) {
                *total = page_total(viewer->toolbar);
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

static int close_viewer(Viewer *viewer)
{
    if (!viewer->process) return 0;
    if (viewer->frame && WaitForSingleObject(viewer->process, 0) == WAIT_TIMEOUT)
        PostMessageW(viewer->frame, WM_CLOSE, 0, 0);
    DWORD code = STILL_ACTIVE;
    DWORD wait = WaitForSingleObject(viewer->process, CLOSE_MS);
    if (wait != WAIT_OBJECT_0) {
        printf("Close timed out, stopping only test PID %lu\n", (unsigned long)viewer->pid);
        TerminateProcess(viewer->process, 125);
        WaitForSingleObject(viewer->process, CLOSE_MS);
    } else {
        GetExitCodeProcess(viewer->process, &code);
        printf("Viewer exit: %lu\n", (unsigned long)code);
    }
    CloseHandle(viewer->process);
    *viewer = (Viewer){0};
    return wait == WAIT_OBJECT_0 && code == 0;
}

static int workflow(const wchar_t *runner, const wchar_t *guest)
{
    static const wchar_t pdf[] = L"Rift86-pages.pdf";
    static const char *const steps[] = {
        "open", "page-count", "page-2", "zoom", "page-3", "close", "reopen"
    };
    Viewer v = {0};
    unsigned completed = 0;
    int total = 0;
    if (!launch(&v, runner, guest, pdf) || !wait_for_page(&v, 1, 64, &total)) goto blocked;
    puts("[open] PASS");
    ++completed;
    if (total != 3) goto blocked;
    puts("[page-count] PASS (3)");
    ++completed;
    if (!send(v.frame, WM_COMMAND, NEXT_PAGE, 0)) goto blocked;
    unsigned baseline = wait_for_page(&v, 2, 64, &total);
    if (!baseline) goto blocked;
    puts("[page-2] PASS");
    ++completed;
    if (!send(v.frame, WM_COMMAND, ZOOM_200, 0) ||
        !wait_for_page(&v, 2, baseline * 3, &total)) goto blocked;
    puts("[zoom] PASS (200%)");
    ++completed;
    if (!send(v.frame, WM_COMMAND, NEXT_PAGE, 0) || !wait_for_page(&v, 3, 64, &total))
        goto blocked;
    puts("[page-3] PASS");
    ++completed;
    if (!close_viewer(&v)) goto blocked;
    puts("[close] PASS");
    ++completed;
    if (!launch(&v, runner, guest, pdf) || !wait_for_page(&v, 1, 64, &total) || total != 3 ||
        !close_viewer(&v)) goto blocked;
    puts("[reopen] PASS");
    puts("SumatraPDF viewer: PASS");
    return 0;

blocked:
    printf("[%s] BLOCKED\n", steps[completed]);
    close_viewer(&v);
    while (++completed < ARRAYSIZE(steps)) printf("[%s] SKIPPED\n", steps[completed]);
    puts("SumatraPDF viewer: BLOCKED");
    return 2;
}

int wmain(int argc, wchar_t **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
#if !defined(_M_ARM) && !defined(__arm__) && !defined(_M_ARM64) && !defined(__aarch64__)
    if (argc == 3 && !wcscmp(argv[1], L"--native")) return workflow(NULL, argv[2]);
#endif
    if (argc == 4 && !wcscmp(argv[1], L"--rift86")) return workflow(argv[2], argv[3]);
    fputs("Usage: sumatra-driver.exe --native SUMATRAPDF.exe | --rift86 RUNNER.exe SUMATRAPDF.exe\n",
          stderr);
    return 1;
}
