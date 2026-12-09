/* Static imports from the supported x86 trials and additional callable bridge exports. */
#include "import_catalog.h"
#include "file_imports.h"
#include "oleaut_imports.h"

#include <stddef.h>
#include <string.h>

static const R86ProcessImport symbols[] = {
    {"OLE32.dll", "OleInitialize"},
    {"OLE32.dll", "OleUninitialize"},
    {"COMCTL32.dll", "InitCommonControlsEx"},
    {"USER32.dll", "RegisterWindowMessageW"},
    {"USER32.dll", "CharPrevExA"},
    {"USER32.dll", "CharUpperW"},
    {"ADVAPI32.dll", "AdjustTokenPrivileges"},
    {"ADVAPI32.dll", "GetFileSecurityW"},
    {"ADVAPI32.dll", "GetTokenInformation"},
    {"ADVAPI32.dll", "LookupPrivilegeValueW"},
    {"ADVAPI32.dll", "OpenProcessToken"},
    {"ADVAPI32.dll", "RegCloseKey"},
    {"ADVAPI32.dll", "RegOpenKeyExW"},
    {"ADVAPI32.dll", "RegQueryValueExW"},
    {"ADVAPI32.dll", "SetFileSecurityW"},
    {"MSVCRT.dll", "??1type_info@@UAE@XZ"},
    {"MSVCRT.dll", "?terminate@@YAXXZ"},
    {"MSVCRT.dll", "_CxxThrowException"},
    {"MSVCRT.dll", "_XcptFilter"},
    {"MSVCRT.dll", "__CxxFrameHandler"},
    {"MSVCRT.dll", "__dllonexit"},
    {"MSVCRT.dll", "__getmainargs"},
    {"MSVCRT.dll", "__p___initenv"},
    {"MSVCRT.dll", "__p__commode"},
    {"MSVCRT.dll", "__p__fmode"},
    {"MSVCRT.dll", "__set_app_type"},
    {"MSVCRT.dll", "__setusermatherr"},
    {"MSVCRT.dll", "_beginthreadex"},
    {"MSVCRT.dll", "_controlfp"},
    {"MSVCRT.dll", "_except_handler3"},
    {"MSVCRT.dll", "_exit"},
    {"MSVCRT.dll", "_ftol"},
    {"MSVCRT.dll", "_get_osfhandle"},
    {"MSVCRT.dll", "_initterm"},
    {"MSVCRT.dll", "_isatty"},
    {"MSVCRT.dll", "_onexit"},
    {"MSVCRT.dll", "_purecall"},
    {"MSVCRT.dll", "exit"},
    {"MSVCRT.dll", "fflush"},
    {"MSVCRT.dll", "fgetc"},
    {"MSVCRT.dll", "fputc"},
    {"MSVCRT.dll", "fputs"},
    {"MSVCRT.dll", "free"},
    {"MSVCRT.dll", "malloc"},
    {"MSVCRT.dll", "memcmp"},
    {"MSVCRT.dll", "memcpy"},
    {"MSVCRT.dll", "memmove"},
    {"MSVCRT.dll", "memset"},
    {"MSVCRT.dll", "realloc"},
    {"MSVCRT.dll", "strcmp"},
    {"MSVCRT.dll", "strlen"},
    {"MSVCRT.dll", "wcscmp"},
    {"MSVCRT.dll", "wcsstr"},
    {"KERNEL32.dll", "CloseHandle"},
    {"KERNEL32.dll", "CompareFileTime"},
    {"KERNEL32.dll", "CreateDirectoryW"},
    {"KERNEL32.dll", "CreateEventW"},
    {"KERNEL32.dll", "CreateFileW"},
    {"KERNEL32.dll", "CreateHardLinkW"},
    {"KERNEL32.dll", "CreateSemaphoreW"},
    {"KERNEL32.dll", "DeleteCriticalSection"},
    {"KERNEL32.dll", "DeleteFileW"},
    {"KERNEL32.dll", "DeviceIoControl"},
    {"KERNEL32.dll", "DosDateTimeToFileTime"},
    {"KERNEL32.dll", "EnterCriticalSection"},
    {"KERNEL32.dll", "FileTimeToDosDateTime"},
    {"KERNEL32.dll", "FileTimeToLocalFileTime"},
    {"KERNEL32.dll", "FileTimeToSystemTime"},
    {"KERNEL32.dll", "FindClose"},
    {"KERNEL32.dll", "FindFirstFileW"},
    {"KERNEL32.dll", "FindNextFileW"},
    {"KERNEL32.dll", "FormatMessageW"},
    {"KERNEL32.dll", "FreeLibrary"},
    {"KERNEL32.dll", "GetCommandLineW"},
    {"KERNEL32.dll", "GetConsoleMode"},
    {"KERNEL32.dll", "GetConsoleScreenBufferInfo"},
    {"KERNEL32.dll", "GetCurrentDirectoryW"},
    {"KERNEL32.dll", "GetCurrentProcess"},
    {"KERNEL32.dll", "GetCurrentProcessId"},
    {"KERNEL32.dll", "GetCurrentThreadId"},
    {"KERNEL32.dll", "GetDiskFreeSpaceExW"},
    {"KERNEL32.dll", "GetDiskFreeSpaceW"},
    {"KERNEL32.dll", "GetFileAttributesW"},
    {"KERNEL32.dll", "GetFileInformationByHandle"},
    {"KERNEL32.dll", "GetFileSize"},
    {"KERNEL32.dll", "GetLastError"},
    {"KERNEL32.dll", "GetErrorMode"},
    {"KERNEL32.dll", "GetLogicalDriveStringsW"},
    {"KERNEL32.dll", "GetModuleFileNameW"},
    {"KERNEL32.dll", "GetModuleHandleA"},
    {"KERNEL32.dll", "GetModuleHandleW"},
    {"KERNEL32.dll", "GetOEMCP"},
    {"KERNEL32.dll", "GetProcAddress"},
    {"KERNEL32.dll", "GetProcessAffinityMask"},
    {"KERNEL32.dll", "GetProcessTimes"},
    {"KERNEL32.dll", "GetStdHandle"},
    {"KERNEL32.dll", "GetSystemInfo"},
    {"KERNEL32.dll", "GetSystemTimeAsFileTime"},
    {"KERNEL32.dll", "GetTempPathW"},
    {"KERNEL32.dll", "GetTickCount"},
    {"KERNEL32.dll", "GetVersion"},
    {"KERNEL32.dll", "GetVersionExW"},
    {"KERNEL32.dll", "GlobalMemoryStatus"},
    {"KERNEL32.dll", "InitializeCriticalSection"},
    {"KERNEL32.dll", "InterlockedIncrement"},
    {"KERNEL32.dll", "IsProcessorFeaturePresent"},
    {"KERNEL32.dll", "LeaveCriticalSection"},
    {"KERNEL32.dll", "LoadLibraryW"},
    {"KERNEL32.dll", "LocalFileTimeToFileTime"},
    {"KERNEL32.dll", "LocalFree"},
    {"KERNEL32.dll", "MapViewOfFile"},
    {"KERNEL32.dll", "MoveFileW"},
    {"KERNEL32.dll", "MoveFileWithProgressW"},
    {"KERNEL32.dll", "MultiByteToWideChar"},
    {"KERNEL32.dll", "OpenEventW"},
    {"KERNEL32.dll", "OpenFileMappingW"},
    {"KERNEL32.dll", "QueryPerformanceCounter"},
    {"KERNEL32.dll", "QueryPerformanceFrequency"},
    {"KERNEL32.dll", "ReadFile"},
    {"KERNEL32.dll", "ReleaseSemaphore"},
    {"KERNEL32.dll", "RemoveDirectoryW"},
    {"KERNEL32.dll", "ResetEvent"},
    {"KERNEL32.dll", "ResumeThread"},
    {"KERNEL32.dll", "SetConsoleCtrlHandler"},
    {"KERNEL32.dll", "SetConsoleMode"},
    {"KERNEL32.dll", "SetCurrentDirectoryW"},
    {"KERNEL32.dll", "SetEndOfFile"},
    {"KERNEL32.dll", "SetEvent"},
    {"KERNEL32.dll", "SetFileApisToOEM"},
    {"KERNEL32.dll", "SetFileAttributesW"},
    {"KERNEL32.dll", "SetFilePointer"},
    {"KERNEL32.dll", "SetFileTime"},
    {"KERNEL32.dll", "SetLastError"},
    {"KERNEL32.dll", "SetProcessAffinityMask"},
    {"KERNEL32.dll", "SetThreadAffinityMask"},
    {"KERNEL32.dll", "UnmapViewOfFile"},
    {"KERNEL32.dll", "VirtualAlloc"},
    {"KERNEL32.dll", "VirtualFree"},
    {"KERNEL32.dll", "WaitForMultipleObjects"},
    {"KERNEL32.dll", "WaitForSingleObject"},
    {"KERNEL32.dll", "WideCharToMultiByte"},
    {"KERNEL32.dll", "WriteFile"},
#include "notepad2_imports.inc"
#include "sumatra_imports.inc"
    {"kernel32.dll", "OpenEventA"},
    {"kernel32.dll", "GetExitCodeThread"},
    {"gdiplus.dll", "@NotificationHook"},
    {"gdiplus.dll", "@NotificationUnhook"},
    {"gdiplus.dll", "GdipBitmapGetPixel"},
    {"gdiplus.dll", "GdipGraphicsClear"},
    {"gdi32.dll", "GetPixel"},
    {"user32.dll", "DeleteMenu"},
    {"user32.dll", "DrawMenuBar"},
    {"gdiplus.dll", "GdipSetPenWidth"},
    {"user32.dll", "GetWindowTextW"},
    {"user32.dll", "GetClassLongW"},
};
_Static_assert(sizeof symbols / sizeof symbols[0] <= R86_PROCESS_IMPORT_SLOTS,
               "process import trace capacity");
_Static_assert(R86_API_VARIANT_CLEAR - R86_API_CREATE_FILE_W + 1 == R86_FIXED_IMPORT_SLOTS,
               "consecutive fixed import slots");

static uint32_t target_index(uint32_t target)
{
    if (r86_process_symbol(target)) return target - R86_PROCESS_IMPORT_BASE;
    uint32_t fixed = target - R86_API_CREATE_FILE_W;
    if (fixed < R86_FIXED_IMPORT_SLOTS) return R86_PROCESS_IMPORT_SLOTS + fixed;
    return UINT32_MAX; /* Includes data imports and the runner's internal guard token. */
}

void r86_import_target_add(R86ImportTargets *set, uint32_t target)
{
    uint32_t index = target_index(target);
    if (index != UINT32_MAX) set->bits[index / 8] |= (uint8_t)(1u << (index % 8));
}

int r86_import_target_has(const R86ImportTargets *set, uint32_t target)
{
    uint32_t index = target_index(target);
    return index != UINT32_MAX && (set->bits[index / 8] & (1u << (index % 8))) != 0;
}

int r86_same_dll(const char *name, const char *canonical)
{
    while (*name || *canonical) {
        unsigned a = (unsigned char)*name++, b = (unsigned char)*canonical++;
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return 0;
    }
    return 1;
}

const R86ProcessImport *r86_process_symbol(uint32_t target)
{
    uint32_t index = target - R86_PROCESS_IMPORT_BASE;
    return index < sizeof symbols / sizeof symbols[0] ? &symbols[index] : NULL;
}

uint32_t r86_process_import(const char *dll, const char *name, uint32_t crt_base)
{
    if (r86_same_dll(dll, "MSVCRT.dll")) {
        if (strcmp(name, "_adjust_fdiv") == 0) return crt_base + R86_CRT_ADJUST_FDIV;
        if (strcmp(name, "_acmdln") == 0) return crt_base + R86_CRT_ACMDLN;
        if (strcmp(name, "_iob") == 0) return crt_base + R86_CRT_IOB;
    }
    if (r86_same_dll(dll, "msvcp60.dll") &&
        !strcmp(name, "?_C@?1??_Nullstr@?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@CAPBDXZ@4DB"))
        return crt_base + R86_CRT_NULLSTR;
    if (r86_same_dll(dll, "msvcp60.dll") &&
        !strcmp(name, "?npos@?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@2IB"))
        return crt_base + R86_CRT_NPOS;
    for (size_t i = 0; i < sizeof symbols / sizeof symbols[0]; ++i)
        if (strcmp(name, symbols[i].name) == 0 && r86_same_dll(dll, symbols[i].dll))
            return R86_PROCESS_IMPORT_BASE + (uint32_t)i;
    return 0;
}
