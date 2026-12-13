#define _POSIX_C_SOURCE 200809L
#include "platform_bridge.h"
#include "platform_handles.h"
#include "file_host.h"
#include "pe_bytes.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { BASE = 0x400000, FRAME = 0x100, PATH = 0x200, DATA = 0x400, COUNT = 0x440 };
static uint8_t ram[2048];
static R86PlatformBridge platform;

static uint32_t call(const char *name, unsigned words, const uint32_t *args)
{
    for (unsigned i = 0; i < words; ++i) r86_put_u32(ram + FRAME + 4 * i, args[i]);
    uint32_t n = words, value = UINT32_MAX;
    assert(r86_platform_dispatch(&platform, name, BASE + FRAME, &n, &value) == 1 && n == words);
    return value;
}

static void wide(unsigned at, const char *text)
{
    for (size_t i = 0; ; ++i) {
        ram[at + i * 2] = (uint8_t)text[i];
        ram[at + i * 2 + 1] = 0;
        if (!text[i]) return;
    }
}

static uint32_t open_file(const char *path, uint32_t access, uint32_t creation)
{
    wide(PATH, path);
    uint32_t args[] = {BASE + PATH, access, 1, 0, creation, 0x80, 0};
    return call("CreateFileW", 7, args);
}

static void system_calls(void)
{
    assert(call("GetCurrentProcess", 0, NULL) == UINT32_MAX);
    assert(call("GetCurrentProcessId", 0, NULL) == (uint32_t)getpid());
    assert(call("GetCurrentThreadId", 0, NULL));
    assert(!call("IsProcessorFeaturePresent", 1, (uint32_t[]){17})); /* XSAVE */
    call("SetLastError", 1, (uint32_t[]){1234});
    assert(call("GetLastError", 0, NULL) == 1234);
    assert(call("GetStdHandle", 1, (uint32_t[]){(uint32_t)-11}) == R86_STDOUT_HANDLE);
    assert(call("QueryPerformanceFrequency", 1, (uint32_t[]){BASE + DATA}));
    assert(pe_u32(ram + DATA) || pe_u32(ram + DATA + 4));
    assert(call("GetCommandLineW", 0, NULL) == platform.process->command_line_w);
    wide(PATH, "R:\\7za.exe");
    uint32_t a[] = {0, BASE + DATA, 4};
    assert(call("GetModuleFileNameW", 3, a) == 4);
    assert(call("GetLastError", 0, NULL) == 122);
    assert(pe_u16(ram + DATA) == 'R' && pe_u16(ram + DATA + 6) == 0);
    a[2] = 16;
    assert(call("GetModuleFileNameW", 3, a) == 10);
}

static void metadata_test(uint32_t h)
{
    enum { INFO = 0x500, FT = 0x550 };
    uint32_t t[] = {h, 0, 0, BASE + FT};
    r86_put_u32(ram + FT, 0x63aea000);
    r86_put_u32(ram + FT + 4, 0x01daa58b); /* Ordinary FILETIME, exact on POSIX. */
    assert(call("SetFileTime", 4, t) == 1);
    assert(call("GetFileInformationByHandle", 2, (uint32_t[]){h, BASE + INFO}) == 1);
    assert(!memcmp(ram + INFO + 20, ram + FT, 8));
    assert(pe_u32(ram + INFO + 36) == 4 && pe_u32(ram + INFO + 40) == 1);
}

static void environment_strings(void)
{
    /* Guest has an empty environment, even when the host has PATH set. */
    wide(PATH, "%PATH%/file");
    const uint32_t units = 12;
    uint32_t args[] = {BASE + PATH, 0, 0};
    assert(call("ExpandEnvironmentStringsW", 3, args) == units);
    args[1] = BASE + DATA;
    args[2] = 2;
    assert(call("ExpandEnvironmentStringsW", 3, args) == units);
    args[2] = units;
    assert(call("ExpandEnvironmentStringsW", 3, args) == units);
    assert(!memcmp(ram + PATH, ram + DATA, 2 * units));

    const uint32_t source = BASE + sizeof ram - 2;
    memset(ram + sizeof ram - 2, 0x66, 2); /* Missing final UTF-16 NUL. */
    r86_put_u32(ram + FRAME, source);
    uint32_t argc = 3, value = 0;
    assert(r86_platform_dispatch(&platform, "ExpandEnvironmentStringsW", BASE + FRAME, &argc, &value) == -1);
    assert(value == source + 2);
    r86_put_u32(ram + FRAME, BASE + PATH);
    r86_put_u32(ram + FRAME + 4, BASE + 32); /* Protected code destination. */
    assert(r86_platform_dispatch(&platform, "ExpandEnvironmentStringsW", BASE + FRAME, &argc, &value) == -1);
    assert(value == BASE + 32);
}

static void environment_lookup(void)
{
    assert(setenv("RIFT86_PLATFORM_TEST", "host-only", 1) == 0);
    wide(PATH, "RIFT86_PLATFORM_TEST");
    strcpy((char *)ram + COUNT, "RIFT86_PLATFORM_TEST");
    memset(ram + DATA, 0xcc, 4);
    assert(!call("GetEnvironmentVariableW", 3, (uint32_t[]){BASE + PATH, BASE + DATA, 2}));
    assert(call("GetLastError", 0, NULL) == 203 && pe_u32(ram + DATA) == 0xcccccccc);
    assert(!call("GetEnvironmentVariableA", 3, (uint32_t[]){BASE + COUNT, 0, 0}));
    assert(call("GetLastError", 0, NULL) == 203);
    assert(!call("GetEnvironmentVariableW", 3, (uint32_t[]){0, 0, 0}));
    assert(call("GetLastError", 0, NULL) == 87);

    const uint32_t end = BASE + sizeof ram;
    memset(ram + sizeof ram - 2, 'x', 2);
    r86_put_u32(ram + FRAME, end - 2);
    uint32_t argc = 3, value = 0;
    assert(r86_platform_dispatch(&platform, "GetEnvironmentVariableW", BASE + FRAME, &argc, &value) == -1);
    assert(value == end);
    assert(unsetenv("RIFT86_PLATFORM_TEST") == 0);
}

static void rename_delete_test(void)
{
    enum { NEW_NAME = 0x600 };
    wide(PATH, "nested/file.bin");
    wide(NEW_NAME, "nested/renamed.bin");
    assert(call("MoveFileW", 2, (uint32_t[]){BASE + PATH, BASE + NEW_NAME}));
    uint32_t other = open_file("nested/file.bin", 0x40000000u, 1);
    assert(other != UINT32_MAX && call("CloseHandle", 1, &other));
    assert(!call("MoveFileW", 2, (uint32_t[]){BASE + NEW_NAME, BASE + PATH}));
    assert(!call("RemoveDirectoryW", 1, (uint32_t[]){BASE + PATH}));
    assert(call("MoveFileWithProgressW", 5, (uint32_t[]){BASE + NEW_NAME, BASE + PATH, 0, 0, 1}));
    struct stat s;
    assert(!stat("nested/file.bin", &s) && s.st_size == 2);
    assert(call("SetFileAttributesW", 2, (uint32_t[]){BASE + PATH, 1}));
    assert(call("GetFileAttributesW", 1, (uint32_t[]){BASE + PATH}) & 1);
    assert(!call("DeleteFileW", 1, (uint32_t[]){BASE + PATH}));
    assert(call("SetFileAttributesW", 2, (uint32_t[]){BASE + PATH, 0x80}));
    assert(call("DeleteFileW", 1, (uint32_t[]){BASE + PATH}));
    wide(PATH, "nested");
    assert(call("RemoveDirectoryW", 1, (uint32_t[]){BASE + PATH}));
}

static void search_path_test(void)
{
    enum { EXTENSION = 0x300, LIST = 0x340 };
    const char full_path[] = "R:\\nested\\file.bin";
    wide(PATH, "file");
    wide(EXTENSION, ".bin");
    wide(LIST, "absent;nested");
    const uint32_t args[] = {BASE + LIST, BASE + PATH, BASE + EXTENSION, 64, BASE + DATA, BASE + COUNT};
    assert(call("SearchPathW", 6, args) == sizeof full_path - 1);
    for (unsigned i = 0; i < sizeof full_path; ++i)
        assert(pe_u16(ram + DATA + 2 * i) == (uint8_t)full_path[i]);
    assert(pe_u32(ram + COUNT) == BASE + DATA + 2 * strlen("R:\\nested\\"));

    wide(PATH, "nested/file.bin");
    uint32_t current[] = {0, BASE + PATH, BASE + EXTENSION, 1, BASE + DATA, BASE + COUNT};
    memset(ram + DATA, 0xcc, 24);
    assert(call("SearchPathW", 6, current) == sizeof full_path);
    assert(pe_u32(ram + DATA) == 0xcccccccc);
    current[3] = 64;
    const uint16_t nested[] = {'n', 'e', 's', 't', 'e', 'd', 0};
    memcpy(platform.current_dir, nested, sizeof nested);
    wide(PATH, "file.bin");
    assert(call("SearchPathW", 6, current) == sizeof full_path - 1);
    platform.current_dir[0] = 0;
    memset(ram + DATA, 0xcc, 24);
    wide(PATH, "nested/missing.ini");
    assert(!call("SearchPathW", 6, current) && call("GetLastError", 0, NULL) == 2);
    wide(PATH, "C:\\Windows\\notepad.exe");
    assert(!call("SearchPathW", 6, current));
    assert(pe_u32(ram + DATA) == 0xcccccccc);
}

static void file_calls(void)
{
    char dir[] = "/tmp/rift86-disk-XXXXXX";
    assert(mkdtemp(dir) && chdir(dir) == 0);
    wide(PATH, "nested");
    assert(call("CreateDirectoryW", 2, (uint32_t[]){BASE + PATH, 0}));
    assert(call("GetFileAttributesW", 1, (uint32_t[]){BASE + PATH}) & 16);
    uint32_t h = open_file("R:\\nested\\file.bin", 0xc0000000u, 1);
    assert(h != UINT32_MAX);
    assert(call("GetFileType", 1, &h) == 1);
    memcpy(ram + DATA, "x\0yz", 4);
    uint32_t io[] = {h, BASE + DATA, 4, BASE + COUNT, 0};
    assert(call("WriteFile", 5, io) && pe_u32(ram + COUNT) == 4);
    assert(call("GetFileSize", 2, (uint32_t[]){h, 0}) == 4);
    metadata_test(h);
    assert(call("SetFilePointer", 4, (uint32_t[]){h, 2, 0, 0}) == 2);
    assert(call("SetEndOfFile", 1, &h));
    assert(call("CloseHandle", 1, &h));
    h = open_file("nested/file.bin", 0x80000000u, 3);
    assert(h != UINT32_MAX);
    io[0] = h;
    memset(ram + DATA, 0xcc, 4);
    assert(call("ReadFile", 5, io) && pe_u32(ram + COUNT) == 2);
    assert(!memcmp(ram + DATA, "x\0\xcc\xcc", 4));
    assert(call("ReadFile", 5, io) && pe_u32(ram + COUNT) == 0);
    assert(call("CloseHandle", 1, &h));
    assert(!call("CloseHandle", 1, &h) && call("GetLastError", 0, NULL) == 6);
    assert(!call("GetFileType", 1, &h) && call("GetLastError", 0, NULL) == 6);

    assert(open_file("../escape", 0x40000000u, 1) == UINT32_MAX);
    assert(open_file("NUL", 0x40000000u, 1) == UINT32_MAX);
    assert(symlink("nested", "redirect") == 0);
    assert(open_file("redirect/should-not-exist", 0x40000000u, 1) == UINT32_MAX);
    assert(access("nested/should-not-exist", F_OK) < 0);
    assert(link("nested/file.bin", "alias") == 0);
    assert(open_file("alias", 0x40000000u, 2) == UINT32_MAX);
    struct stat s;
    assert(stat("nested/file.bin", &s) == 0 && s.st_size == 2);
    search_path_test();
    assert(!unlink("alias") && !unlink("redirect"));
    rename_delete_test();
    assert(!chdir("/") && !rmdir(dir));
}

int main(void)
{
    R86PeImage image = {.bytes = ram, .base = BASE, .size = sizeof ram,
                        .code_rva = 32, .code_size = 24};
    R86Process process = {.image = &image, .command_line_w = BASE + PATH, .module_name_w = BASE + PATH};
    R86FileBridge files;
    r86_file_bridge_init(&files, ram, sizeof ram, BASE);
    platform = (R86PlatformBridge){.process = &process, .image = &image, .files = &files};
    system_calls();
    environment_strings();
    environment_lookup();
    file_calls();
    uint32_t n = 1, value;
    r86_put_u32(ram + FRAME, BASE + 32);
    assert(r86_platform_dispatch(&platform, "QueryPerformanceCounter", BASE + FRAME, &n, &value) == -1);
    assert(value == BASE + 32);
    r86_file_bridge_close(&files);
    puts("PASS: platform clocks, process state, bounded file I/O, path and handle isolation");
}
