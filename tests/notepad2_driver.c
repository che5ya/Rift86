/* Native and Rift86 routes drive the same Notepad2 4.2.25 document window.
 * Scintilla's SCI_* calls below take only integers, including GETCHARAT.
 * Never pass private pointers between processes or use the system clipboard. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum {
    SCI_GETLENGTH = 2006, SCI_GETCHARAT = 2007, SCI_REDO = 2011, SCI_GOTOLINE = 2024,
    SCI_BEGINUNDOACTION = 2078, SCI_ENDUNDOACTION = 2079, SCI_UNDO = 2176,
    SCI_GETCODEPAGE = 2137, SCI_GETSELECTIONSTART = 2143, SCI_GETSELECTIONEND = 2145,
    SCI_HOME = 2312, SCI_LINEENDEXTEND = 2315,
    IDM_FILE_SAVE = 40004, OPEN_MS = 30000, SAVE_MS = 5000, MESSAGE_MS = 1000
};

#define FIRST L"\uccab \uc904\r\n"
#define SECOND L"\ub458\uc9f8 \uc904"
#define REPLACEMENT L"\uc218\uc815\ud55c \uc904"
static const wchar_t document[] = L"\ud55c\uae00.txt";
static const char *const stages[] = {"open", "interface", "edit", "undo", "redo", "save", "close", "reopen"};

typedef struct {
    uint8_t bytes[128]; /* BOM followed by UTF-8 document bytes. */
    DWORD length;
} Document;

typedef struct {
    HANDLE handle;
    DWORD pid;
    HWND window, editor;
} Child;

static int encode(Document *out, const wchar_t *wide)
{
    memcpy(out->bytes, "\xef\xbb\xbf", 3);
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, (int)wcslen(wide),
                                (char *)out->bytes + 3, sizeof out->bytes - 3, NULL, NULL);
    if (n <= 0) return 0;
    out->length = 3 + (DWORD)n;
    return 1;
}

static int create_input(const Document *original)
{
    HANDLE file = CreateFileW(document, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    DWORD written = 0;
    int ok = WriteFile(file, original->bytes, original->length, &written, NULL)
             && written == original->length;
    if (!CloseHandle(file)) ok = 0;
    return ok;
}

static int file_matches(const Document *want)
{
    HANDLE file = CreateFileW(document, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE |
                              FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    uint8_t bytes[sizeof want->bytes + 1];
    DWORD n = 0;
    int ok = ReadFile(file, bytes, sizeof bytes, &n, NULL)
             && n == want->length && !memcmp(bytes, want->bytes, n);
    CloseHandle(file);
    return ok;
}

/* Duplicate the supplied standard handles so traces reach the caller's redirected files.
 * A GUI-only parent can have missing standard handles. */
static HANDLE child_stream(DWORD which)
{
    HANDLE source = GetStdHandle(which), duplicate = NULL;
    HANDLE self = GetCurrentProcess();
    if (source && source != INVALID_HANDLE_VALUE &&
        DuplicateHandle(self, source, self, &duplicate, 0, TRUE, DUPLICATE_SAME_ACCESS))
        return duplicate;
    SECURITY_ATTRIBUTES attrs = {sizeof attrs, NULL, TRUE};
    return CreateFileW(L"NUL", which == STD_INPUT_HANDLE ? GENERIC_READ : GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, &attrs, OPEN_EXISTING, 0, NULL);
}

static int launch(Child *child, const wchar_t *runner, const wchar_t *guest)
{
    const wchar_t *exe = runner ? runner : guest;
    /* Both paths identify actual files; a double quote is not a legal Win32 filename
     * character. The document argument is relative to the fresh trial's working directory. */
    size_t cap = wcslen(guest) + (runner ? wcslen(runner) : 0) + wcslen(document) + 64;
    if (cap >= 32768) return 0;
    wchar_t *line = malloc(cap * sizeof *line);
    if (!line) return 0;
    int n = runner
        ? swprintf(line, cap, L"\"%ls\" --trace --process \"%ls\" \"%ls\"", runner, guest, document)
        : swprintf(line, cap, L"\"%ls\" \"%ls\"", guest, document);
    STARTUPINFOW start = {0};
    PROCESS_INFORMATION proc = {0};
    start.cb = sizeof start;
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = child_stream(STD_INPUT_HANDLE);
    start.hStdOutput = child_stream(STD_OUTPUT_HANDLE);
    start.hStdError = child_stream(STD_ERROR_HANDLE);
    int ok = n > 0 && start.hStdInput != INVALID_HANDLE_VALUE &&
             start.hStdOutput != INVALID_HANDLE_VALUE && start.hStdError != INVALID_HANDLE_VALUE &&
             CreateProcessW(exe, line, NULL, NULL, TRUE, 0, NULL, NULL, &start, &proc);
    DWORD error = ok ? 0 : GetLastError();
    if (start.hStdInput != INVALID_HANDLE_VALUE) CloseHandle(start.hStdInput);
    if (start.hStdOutput != INVALID_HANDLE_VALUE) CloseHandle(start.hStdOutput);
    if (start.hStdError != INVALID_HANDLE_VALUE) CloseHandle(start.hStdError);
    free(line);
    if (!ok) {
        printf("Launch failed, Win32 error %lu\n", (unsigned long)error);
        return 0;
    }
    CloseHandle(proc.hThread);
    *child = (Child){proc.hProcess, proc.dwProcessId, NULL, NULL};
    printf("Launched %s PID %lu with default editor settings\n", runner ? "Rift86" : "Notepad2",
           (unsigned long)child->pid);
    fflush(stdout);
    return 1;
}

static int owns(const Child *child, HWND hwnd)
{
    DWORD pid = 0;
    return hwnd && GetWindowThreadProcessId(hwnd, &pid) && pid == child->pid
           && WaitForSingleObject(child->handle, 0) == WAIT_TIMEOUT;
}

static BOOL CALLBACK find_editor(HWND hwnd, LPARAM parameter)
{
    Child *child = (Child *)parameter;
    wchar_t name[48];
    if (owns(child, hwnd) && IsWindowVisible(hwnd) && GetClassNameW(hwnd, name, 48)
        && !wcscmp(name, L"Scintilla")) {
        child->editor = hwnd;
        return FALSE;
    }
    return TRUE;
}

static BOOL CALLBACK find_window(HWND hwnd, LPARAM parameter)
{
    Child *child = (Child *)parameter;
    wchar_t name[48];
    if (owns(child, hwnd) && IsWindowVisible(hwnd) && GetClassNameW(hwnd, name, 48)
        && !wcsncmp(name, L"Notepad2", 8)) {
        EnumChildWindows(hwnd, find_editor, parameter);
        if (child->editor) {
            child->window = hwnd;
            return FALSE;
        }
    }
    return TRUE;
}

static int message(const Child *child, HWND hwnd, UINT id, WPARAM argument, DWORD_PTR *result)
{
    return owns(child, hwnd) && SendMessageTimeoutW(hwnd, id, argument, id == WM_CHAR ? 1 : 0,
            SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, MESSAGE_MS, result) != 0;
}

static int editor_matches(const Child *child, const Document *want)
{
    DWORD_PTR v = 0;
    HWND editor = child->editor;
    if (!message(child, editor, SCI_GETCODEPAGE, 0, &v) || v != CP_UTF8 ||
        !message(child, editor, SCI_GETLENGTH, 0, &v) || v != want->length - 3)
        return 0;
    for (DWORD i = 3; i < want->length; ++i) {
        if (!message(child, editor, SCI_GETCHARAT, i - 3, &v) || (uint8_t)v != want->bytes[i])
            return 0;
    }
    return 1;
}

static int open_document(Child *child, const wchar_t *runner, const wchar_t *guest,
                         const Document *want)
{
    if (!launch(child, runner, guest)) return 0;
    ULONGLONG start = GetTickCount64();
    do {
        if (WaitForSingleObject(child->handle, 0) != WAIT_TIMEOUT) break;
        if (!child->editor) EnumWindows(find_window, (LPARAM)child);
        if (child->editor && editor_matches(child, want)) return 1;
        Sleep(100);
    } while (GetTickCount64() - start < OPEN_MS);
    DWORD exit_code = 0;
    if (GetExitCodeProcess(child->handle, &exit_code) && exit_code != STILL_ACTIVE)
        printf("Child exited before opening the expected document, code %lu\n", (unsigned long)exit_code);
    else
        printf("Timed out waiting for %s\n", child->editor ? "the expected UTF-8 editor contents" :
               "a visible Notepad2 window with a Scintilla child belonging to the launched PID");
    return 0;
}

static int editor_visible(const Child *child)
{
    RECT frame, editor;
    HMENU menu = GetMenu(child->window);
    if (!GetClientRect(child->window, &frame) || !GetClientRect(child->editor, &editor) ||
        editor.right < frame.right / 2 || editor.bottom < frame.bottom / 2 ||
        editor.right < 144 || editor.bottom < 32 || !menu || GetMenuItemCount(menu) < 2) return 0;
    HMENU file = GetSubMenu(menu, 0);
    if (!file || GetMenuState(file, IDM_FILE_SAVE, MF_BYCOMMAND) == UINT32_MAX) return 0;
    HDC dc = GetDC(child->editor);
    if (!dc) return 0;
    unsigned dark = 0, light = 0;
    for (int y = 4; y < 32; ++y) {
        for (int x = 25; x < 144; ++x) {
            COLORREF pixel = GetPixel(dc, x, y);
            if (pixel == CLR_INVALID) continue;
            if (GetRValue(pixel) < 96 && GetGValue(pixel) < 96 && GetBValue(pixel) < 96) ++dark;
            if (GetRValue(pixel) > 208 && GetGValue(pixel) > 208 && GetBValue(pixel) > 208) ++light;
        }
    }
    ReleaseDC(child->editor, dc);
    return dark >= 6 && light >= 32;
}

static int editor_interface(const Child *child)
{
    ULONGLONG start = GetTickCount64();
    while (!editor_visible(child)) {
        if (!owns(child, child->window) || GetTickCount64() - start >= SAVE_MS) {
            RECT frame = {0}, editor = {0};
            GetClientRect(child->window, &frame);
            GetClientRect(child->editor, &editor);
            printf("Editor client %ldx%ld in %ldx%ld frame, menu items %d\n", editor.right,
                   editor.bottom, frame.right, frame.bottom, GetMenuItemCount(GetMenu(child->window)));
            return 0;
        }
        Sleep(50);
    }
    HMENU edit = GetSubMenu(GetMenu(child->window), 1);
    DWORD_PTR observed;
    if (!edit || !SendMessageTimeoutW(child->window, WM_INITMENUPOPUP, (WPARAM)edit, 1,
                                     SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, SAVE_MS, &observed) ||
        !owns(child, child->window)) return 0;
    RECT box;
    if (!GetClientRect(child->editor, &box)) return 0;
    LPARAM point = MAKELPARAM(box.right - 18, 6); /* End of the first line, inside the editor. */
    if (!SendMessageTimeoutW(child->editor, WM_LBUTTONDOWN, MK_LBUTTON, point, SMTO_ABORTIFHUNG,
                             MESSAGE_MS, &observed) ||
        !SendMessageTimeoutW(child->editor, WM_LBUTTONUP, 0, point, SMTO_ABORTIFHUNG,
                             MESSAGE_MS, &observed)) return 0;
    int expected = WideCharToMultiByte(CP_UTF8, 0, FIRST, (int)wcslen(FIRST) - 2, NULL, 0, NULL, NULL);
    if (!message(child, child->editor, SCI_GETSELECTIONSTART, 0, &observed) || observed != (DWORD_PTR)expected)
        return 0;
    if (!SendMessageTimeoutW(child->editor, WM_KEYDOWN, VK_HOME, 1, SMTO_ABORTIFHUNG, MESSAGE_MS, &observed))
        return 0;
    return message(child, child->editor, SCI_GETSELECTIONSTART, 0, &observed) && observed == 0;
}

static int edit_line(const Child *child, const Document *original, const Document *want)
{
    DWORD_PTR v = 0, from = 0, to = 0;
    HWND ed = child->editor;
    /* Scintilla's own caret and selection operations. Leave both original CRLFs in place. */
    if (!message(child, ed, SCI_GOTOLINE, 1, &v) || !message(child, ed, SCI_HOME, 0, &v) ||
        !message(child, ed, SCI_LINEENDEXTEND, 0, &v) ||
        !message(child, ed, SCI_GETSELECTIONSTART, 0, &from) ||
        !message(child, ed, SCI_GETSELECTIONEND, 0, &to)) return 0;
    int prefix = WideCharToMultiByte(CP_UTF8, 0, FIRST, (int)wcslen(FIRST), NULL, 0, NULL, NULL);
    if (from != (DWORD_PTR)prefix || to != original->length - 3 - 2) {
        printf("Selection bytes [%lu,%lu), expected [%d,%lu)\n", (unsigned long)from,
               (unsigned long)to, prefix, (unsigned long)(original->length - 5));
        return 0;
    }
    if (!message(child, ed, SCI_BEGINUNDOACTION, 0, &v)) return 0;
    int typed = 1;
    for (const wchar_t *ch = REPLACEMENT; *ch && typed; ++ch)
        typed = message(child, ed, WM_CHAR, *ch, &v);
    return message(child, ed, SCI_ENDUNDOACTION, 0, &v) && typed && editor_matches(child, want);
}

static int save_document(const Child *child, const Document *want)
{
    DWORD_PTR ignored = 0;
    if (!message(child, child->window, WM_COMMAND, IDM_FILE_SAVE, &ignored)) return 0;
    ULONGLONG start = GetTickCount64();
    do {
        if (file_matches(want)) return 1;
        Sleep(100);
    } while (GetTickCount64() - start < SAVE_MS);
    return 0;
}

static int close_document(Child *child)
{
    if (!child->handle) return 1;
    if (owns(child, child->window)) PostMessageW(child->window, WM_CLOSE, 0, 0);
    DWORD code = STILL_ACTIVE;
    DWORD waited = WaitForSingleObject(child->handle, SAVE_MS);
    if (waited == WAIT_OBJECT_0 && GetExitCodeProcess(child->handle, &code) && code)
        printf("Child exited with code %lu\n", (unsigned long)code);
    if (waited != WAIT_OBJECT_0) {
        printf("Stopping only the launched PID %lu after the close timeout\n", (unsigned long)child->pid);
        TerminateProcess(child->handle, 125);
        WaitForSingleObject(child->handle, SAVE_MS);
    }
    CloseHandle(child->handle);
    *child = (Child){0};
    return waited == WAIT_OBJECT_0 && !code;
}

static int workflow(const wchar_t *runner, const wchar_t *guest)
{
    Document original, want;
    if (!encode(&original, FIRST SECOND L"\r\n") || !encode(&want, FIRST REPLACEMENT L"\r\n")
        || !create_input(&original)) {
        printf("Cannot create a new U+D55C U+AE00.txt input in this directory (Win32 %lu)\n",
               (unsigned long)GetLastError());
        puts("Notepad2 workflow: FAIL");
        return 1;
    }
    printf("Input: U+D55C U+AE00.txt, UTF-8 BOM and CRLF, %lu bytes\n", (unsigned long)original.length);
    Child child = {0};
    unsigned stage = 0;
    if (!open_document(&child, runner, guest, &original)) goto blocked;
    puts("[open] PASS");
    ++stage;
    if (!editor_interface(&child)) goto blocked;
    puts("[interface] PASS");
    ++stage;
    if (!edit_line(&child, &original, &want)) goto blocked;
    puts("[edit] PASS");
    ++stage;
    DWORD_PTR ignored = 0;
    if (!message(&child, child.editor, SCI_UNDO, 0, &ignored) || !editor_matches(&child, &original))
        goto blocked;
    puts("[undo] PASS");
    ++stage;
    if (!message(&child, child.editor, SCI_REDO, 0, &ignored) || !editor_matches(&child, &want))
        goto blocked;
    puts("[redo] PASS");
    ++stage;
    if (!save_document(&child, &want)) goto blocked;
    puts("[save] PASS");
    ++stage;
    if (!close_document(&child)) goto blocked;
    puts("[close] PASS");
    ++stage;
    if (!open_document(&child, runner, guest, &want) || !close_document(&child) || !file_matches(&want))
        goto blocked;
    puts("[reopen] PASS");
    printf("Verified editor text and all %lu saved bytes with BOM and CRLF\n", (unsigned long)want.length);
    puts("Notepad2 workflow: PASS");
    return 0;

blocked:
    close_document(&child);
    const char *const reasons[] = {
        "original text did not open in the launched editor", "editor layout, menu, text paint or caret input failed",
        "selection, typing or edited text differed",
        "undo did not restore the exact original editor bytes", "redo did not restore the exact edited bytes",
        "save did not produce the expected file bytes", "the editor did not close cleanly",
        "a fresh instance did not reopen and close the saved document correctly"
    };
    printf("[%s] BLOCKED: %s\n", stages[stage], reasons[stage]);
    while (++stage < sizeof stages / sizeof stages[0]) printf("[%s] SKIPPED\n", stages[stage]);
    puts("Notepad2 workflow: BLOCKED");
    return 2;
}

int wmain(int argc, wchar_t **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 3 && !wcscmp(argv[1], L"--native")) {
#if defined(_M_ARM) || defined(__arm__) || defined(_M_ARM64) || defined(__aarch64__)
        fputs("Native x86 reference requires x86 or x64 Windows\n", stderr);
        return 1;
#else
        return workflow(NULL, argv[2]);
#endif
    }
    if (argc == 4 && !wcscmp(argv[1], L"--rift86"))
        return workflow(argv[2], argv[3]);
    fputs("Usage: notepad2-driver.exe --native NOTEPAD2.exe | --rift86 RUNNER.exe NOTEPAD2.exe\n", stderr);
    return 1;
}
