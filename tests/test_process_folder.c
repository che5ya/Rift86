#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "process_folder.h"
#include "pe_bytes.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define go _chdir
#define cwd _getcwd
#define remove_dir _rmdir
#else
#include <unistd.h>
#define go chdir
#define cwd getcwd
#define remove_dir rmdir
#endif

enum { BASE = 0x400000, DEST = BASE + 128 };
static uint8_t bytes[1024];
static R86PeImage image = {.base = BASE, .bytes = bytes, .size = sizeof bytes,
                           .code_rva = 850, .code_size = 22};
static R86Process process = {.image = &image};
static R86PlatformBridge bridge = {.image = &image, .process = &process};

static uint32_t call(const char *name, unsigned words, const uint32_t *args, int expected)
{
    for (unsigned i = 0; i < words; ++i) r86_put_u32(bytes + 4*i, args[i]);
    uint32_t argc = words, value = UINT32_MAX;
    assert(r86_folder_dispatch(&bridge, name, BASE, &argc, &value) == expected);
    if (expected == 1) assert(argc == words);
    return value;
}

static uint32_t folder(unsigned csidl)
{
    return call("SHGetFolderPathW", 5, (uint32_t[]){0, csidl, 0, 0, DEST}, 1);
}

static uint32_t special(unsigned csidl, int create)
{
    return call("SHGetSpecialFolderPathW", 4, (uint32_t[]){0, DEST, csidl, (uint32_t)create}, 1);
}

static void check_path(const char *path)
{
    for (unsigned i = 0;; ++i) {
        assert(pe_u16(bytes + DEST - BASE + 2 * i) == (uint8_t)path[i]);
        if (!path[i]) break;
    }
}

static void folder_tests(void)
{
    assert(!call("SHAddToRecentDocs", 2, (uint32_t[]){3,DEST}, 1));
    r86_put_u32(bytes + DEST - BASE, 152); /* NOTIFYICONDATAW version 1 size. */
    assert(!call("Shell_NotifyIconW", 2, (uint32_t[]){2,DEST}, 1));
    assert(call("Shell_NotifyIconW", 2, (uint32_t[]){2,BASE+sizeof bytes-4}, -1) ==
           BASE+sizeof bytes-4);
    /* Changing the guest cwd does not change the guest user's profile root. */
    bridge.current_dir[0] = 'x';
    assert(folder(0x28) == 0); check_path("R:\\");
    assert(!special(0x10, 0)); check_path("");
    assert(special(0x10, 1)); check_path("R:\\Desktop");
    assert(special(0x10, 0)); check_path("R:\\Desktop");
    assert(folder(0x05) == 0x80070003); check_path("");
    assert(folder(0x4000 | 0x05) == 0); check_path("R:\\Documents");
    assert(folder(0x05) == 0x80070003);  /* DONT_VERIFY did not create it. */
    assert(folder(0x8000 | 0x05) == 0); check_path("R:\\Documents");
    assert(folder(0x8000 | 0x1a) == 0); check_path("R:\\AppData\\Roaming");
    assert(folder(0x1a) == 0);
    assert(!remove_dir("AppData/Roaming") && !remove_dir("AppData"));
    assert(!remove_dir("Desktop") && !remove_dir("Documents"));

    assert(folder(0xff) == 0x80070057); check_path("");
    assert(!special(0xff, 1));
    assert(call("SHGetFolderPathW", 5, (uint32_t[]){0, 0x10, 99, 0, DEST}, 1) == 0x80070057);
    assert(call("SHGetFolderPathW", 5, (uint32_t[]){0, 0x8010, 0, 0, BASE+700}, -1) == BASE+700);
    assert(!special(0x10, 0));  /* Failed output validation before mkdir. */
    uint32_t argc = 4, value = 0;
    assert(r86_folder_dispatch(&bridge, "SHGetFolderPathW", BASE, &argc, &value) == -1 && value == BASE);
    assert(!r86_folder_dispatch(&bridge, "SHGetFolderPathA", BASE, &argc, &value));
    FILE *file = fopen("Desktop", "wb");
    assert(file && !fclose(file));
    assert(!special(0x10, 1) && !remove("Desktop")); /* A regular file is not a folder. */
#ifndef _WIN32
    assert(!symlink("..", "AppData"));
    assert(folder(0x8000 | 0x1a) != 0);
    assert(!unlink("AppData"));
#endif
}

int main(void)
{
    char previous[4096];
    assert(cwd(previous, sizeof previous));
#ifdef _WIN32
    char parent[MAX_PATH], dir[MAX_PATH];
    assert(GetTempPathA(MAX_PATH, parent) && GetTempFileNameA(parent, "r86", 0, dir));
    assert(DeleteFileA(dir) && CreateDirectoryA(dir, NULL));
#else
    char dir[] = "/tmp/rift86-known-folders-XXXXXX";
    assert(mkdtemp(dir));
#endif
    assert(!go(dir));
    folder_tests();
    assert(!go(previous) && !remove_dir(dir));
    puts("PASS: guest shell folders, creation, verification and guest output bounds");
    return 0;
}
