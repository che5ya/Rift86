/* Trusted, locally installed helper for Windows RT ConstrainedLanguage. */
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <wchar.h>

enum { FILE_LIMIT = 8 * 1024 * 1024, WAIT_MS = 20000 };

static BOOL hash_file(const wchar_t *path)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    LARGE_INTEGER size;
    BOOL ok = GetFileSizeEx(file, &size) && size.QuadPart <= FILE_LIMIT &&
              BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0)) &&
              BCRYPT_SUCCESS(BCryptCreateHash(algorithm, &hash, NULL, 0, NULL, 0, 0));
    unsigned char buffer[16384], digest[32];
    DWORD amount, remaining = ok ? (DWORD)size.QuadPart : 0;
    while (ok && remaining != 0) {
        DWORD requested = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        ok = ReadFile(file, buffer, requested, &amount, NULL) && amount != 0 &&
             BCRYPT_SUCCESS(BCryptHashData(hash, buffer, amount, 0));
        if (ok) {
            remaining -= amount;
        }
    }
    ok = ok && BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof(digest), 0));
    if (ok) {
        for (size_t i = 0; i < sizeof(digest); i++) {
            printf("%02x", (unsigned)digest[i]);
        }
        putchar('\n');
    }
    if (hash) {
        BCryptDestroyHash(hash);
    }
    if (algorithm) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    CloseHandle(file);
    return ok;
}

static HANDLE output_file(const wchar_t *directory, const wchar_t *name, SECURITY_ATTRIBUTES *security)
{
    wchar_t path[MAX_PATH];
    if (swprintf(path, MAX_PATH, L"%ls\\%ls", directory, name) < 0) {
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, security, CREATE_NEW,
                       FILE_ATTRIBUTE_NORMAL, NULL);
}

static BOOL wait_for_child(HANDLE job, PROCESS_INFORMATION *child)
{
    BOOL ok = AssignProcessToJobObject(job, child->hProcess) &&
              ResumeThread(child->hThread) != (DWORD)-1;
    if (!ok) {
        TerminateProcess(child->hProcess, 1);
        WaitForSingleObject(child->hProcess, 5000);
        return FALSE;
    }
    DWORD wait = WaitForSingleObject(child->hProcess, WAIT_MS);
    DWORD exit_code;
    if (wait == WAIT_OBJECT_0 && GetExitCodeProcess(child->hProcess, &exit_code)) {
        printf("exit:%lu\n", (unsigned long)exit_code);
        return TRUE;
    }
    if (wait == WAIT_TIMEOUT && TerminateJobObject(job, 1) &&
        WaitForSingleObject(child->hProcess, 5000) == WAIT_OBJECT_0) {
        puts("timeout");
        return TRUE;
    }
    return FALSE;
}

static BOOL run_child(const wchar_t *directory, const wchar_t *exe, wchar_t *command)
{
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (!job) {
        return FALSE;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;

    SECURITY_ATTRIBUTES inheritable = {sizeof(inheritable), NULL, TRUE};
    STARTUPINFOW startup = {.cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES};
    startup.hStdInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    startup.hStdOutput = output_file(directory, L"stdout.txt", &inheritable);
    startup.hStdError = output_file(directory, L"stderr.txt", &inheritable);
    PROCESS_INFORMATION child;
    BOOL ok = startup.hStdInput != INVALID_HANDLE_VALUE &&
              startup.hStdOutput != INVALID_HANDLE_VALUE &&
              startup.hStdError != INVALID_HANDLE_VALUE &&
              SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
              CreateProcessW(exe, command, NULL, NULL, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
                             NULL, directory, &startup, &child);
    if (ok) {
        ok = wait_for_child(job, &child);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
    }
    CloseHandle(job);
    HANDLE streams[] = {startup.hStdInput, startup.hStdOutput, startup.hStdError};
    for (size_t i = 0; i < sizeof(streams) / sizeof(streams[0]); i++) {
        if (streams[i] != INVALID_HANDLE_VALUE) {
            CloseHandle(streams[i]);
        }
    }
    return ok;
}

static BOOL fixed_test(const wchar_t *operation, const wchar_t *directory)
{
    wchar_t path[MAX_PATH];
    if (wcslen(directory) >= MAX_PATH - 32) {
        return FALSE;
    }
    if (wcscmp(operation, L"probe") == 0) {
        DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (!length || length >= MAX_PATH) {
            return FALSE;
        }
        wchar_t command[] = L"Rift86RtLab.exe probe-child";
        return run_child(directory, path, command);
    }
    if (wcscmp(operation, L"smoke") == 0 &&
        swprintf(path, MAX_PATH, L"%ls\\rift86-run.exe", directory) >= 0) {
        wchar_t command[] = L"rift86-run.exe return42.exe";
        return run_child(directory, path, command);
    }
    return FALSE;
}

int wmain(int argc, wchar_t **argv)
{
    if (argc == 2 && wcscmp(argv[1], L"probe-child") == 0) {
        puts("Rift86 probe");
        return 0;
    }
    if (argc != 3) {
        return 2;
    }
    BOOL ok = wcscmp(argv[1], L"hash") == 0 ? hash_file(argv[2]) : fixed_test(argv[1], argv[2]);
    return ok ? 0 : 1;
}
