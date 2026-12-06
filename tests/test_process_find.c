#define _POSIX_C_SOURCE 200809L
#include "process_find.h"
#include "pe_bytes.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { BASE = 0x400000, PATH_RVA = 64, DATA_RVA = 1024 };
static uint8_t ram[2048];
static R86PeImage image = {.bytes = ram, .size = sizeof ram, .base = BASE};
static R86Process process = {.image = &image};
static R86PlatformBridge platform = {.process = &process};
static R86FindBridge find = {.platform = &platform};

static uint32_t call(const char *name, uint32_t first, uint32_t second, int status)
{
    uint32_t argc = 7, value = 0;
    r86_put_u32(ram, first);
    r86_put_u32(ram + 4, second);
    assert(r86_find_dispatch(&find, name, BASE, &argc, &value) == status);
    assert(argc == (!strcmp(name, "FindClose") || !strcmp(name, "SetCurrentDirectoryW") ? 1u : 2u));
    return value;
}

static void path(const char *pattern)
{
    size_t len = strlen(pattern);
    for (size_t i = 0; i <= len; ++i) {
        ram[PATH_RVA + 2 * i] = (uint8_t)pattern[i];
        ram[PATH_RVA + 2 * i + 1] = 0;
    }
}

static uint32_t start(const char *pattern)
{
    path(pattern);
    return call("FindFirstFileW", BASE + PATH_RVA, BASE + DATA_RVA, 1);
}

static void check_names(void)
{
    uint8_t *data = ram + DATA_RVA;
    ram[DATA_RVA - 1] = 0x55;
    ram[DATA_RVA + 592] = 0xaa;
    uint32_t id = start("R:\\*.*");
    assert(id != UINT32_MAX);
    unsigned files = 0, dirs = 0;
    do {
        assert(pe_u32(data + 20) || pe_u32(data + 24)); /* LastWriteTime. */
        if (data[0] & 0x10) {
            assert(pe_u16(data + 44) == 'n');
            assert(!pe_u32(data + 28) && !pe_u32(data + 32));
            ++dirs;
        } else {
            assert(pe_u16(data + 44) == 0xd55c && pe_u16(data + 46) == 0xae00);
            assert(!pe_u32(data + 28) && pe_u32(data + 32) == 3);
            ++files;
        }
    } while (call("FindNextFileW", id, BASE + DATA_RVA, 1));
    assert(dirs == 1 && files == 1 && platform.last_error == 18);
    assert(ram[DATA_RVA - 1] == 0x55 && ram[DATA_RVA + 592] == 0xaa);
    assert(call("FindClose", id, 0, 1) == 1);
    assert(call("FindClose", id, 0, 1) == 0 && platform.last_error == 6);
    assert(call("FindNextFileW", id, BASE + DATA_RVA, 1) == 0 && platform.last_error == 6);
}

static void check_search(void)
{
    uint32_t one = start("R:\\nested\\?ayload.BIN");
    assert(one != UINT32_MAX && pe_u16(ram + DATA_RVA + 44) == 'p');
    uint32_t two = start("nested/*");
    assert(two != UINT32_MAX && two != one);
    assert(call("FindNextFileW", one, BASE + sizeof ram - 2, -1) == BASE + sizeof ram - 2);
    assert(!call("FindNextFileW", one, BASE + DATA_RVA, 1) && platform.last_error == 18);
    assert(!call("FindNextFileW", two, BASE + DATA_RVA, 1) && platform.last_error == 18);
    assert(start("empty*") == UINT32_MAX && platform.last_error == 2);
    assert(start("..\\*") == UINT32_MAX && platform.last_error == 123);
    assert(start("escape\\*") == UINT32_MAX);
    assert(start("escape") == UINT32_MAX && platform.last_error == 2);
    assert(call("FindFirstFileW", BASE + sizeof ram - 1, BASE + DATA_RVA, -1) == BASE + sizeof ram - 1);
    r86_find_close(&find);
    assert(!find.searches);
}

static void check_cwd(void)
{
    const uint8_t root[] = {'R', 0, ':', 0, '\\', 0, 0, 0};
    memset(ram + DATA_RVA, 0xcc, sizeof root + 1);
    assert(call("GetCurrentDirectoryW", 0, 0, 1) == 4);
    assert(call("GetCurrentDirectoryW", 3, BASE + DATA_RVA, 1) == 4);
    assert(ram[DATA_RVA] == 0xcc);
    assert(call("GetCurrentDirectoryW", 4, BASE + DATA_RVA, 1) == 3);
    assert(!memcmp(ram + DATA_RVA, root, sizeof root) && ram[DATA_RVA + sizeof root] == 0xcc);
    assert(call("GetCurrentDirectoryW", 4, BASE + sizeof ram - 1, -1) == BASE + sizeof ram - 1);
    path("nested");
    assert(call("SetCurrentDirectoryW", BASE + PATH_RVA, 0, 1));
    assert(call("GetCurrentDirectoryW", 0, 0, 1) == 10);
    assert(call("GetCurrentDirectoryW", 10, BASE + DATA_RVA, 1) == 9);
    const char guest_dir[] = "R:\\nested";
    for (size_t i = 0; i < sizeof guest_dir; ++i)
        assert(pe_u16(ram + DATA_RVA + 2*i) == (unsigned)guest_dir[i]);
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        uint32_t file = start(attempt ? "R:payload.bin" : "payload.bin");
        assert(file != UINT32_MAX && call("FindClose", file, 0, 1));
    }
    path("payload.bin");
    assert(!call("SetCurrentDirectoryW", BASE + PATH_RVA, 0, 1) && platform.last_error == 267);
    path("..\\..");
    assert(!call("SetCurrentDirectoryW", BASE + PATH_RVA, 0, 1));
    path("..\\escape");
    assert(!call("SetCurrentDirectoryW", BASE + PATH_RVA, 0, 1));
    assert(call("GetCurrentDirectoryW", 0, 0, 1) == 10); /* Retains nested on failure. */
    path("..");
    assert(call("SetCurrentDirectoryW", BASE + PATH_RVA, 0, 1));
    assert(call("GetCurrentDirectoryW", 4, BASE + DATA_RVA, 1) == 3);
    uint32_t argc = 1, value = 0;
    assert(r86_find_dispatch(&find, "FindFirstFileW", BASE, &argc, &value) == -1 && value == BASE);
    assert(!r86_find_dispatch(&find, "Unrelated", BASE, &argc, &value));
}

int main(void)
{
    char dir[] = "/tmp/rift86-find-XXXXXX";
    int cwd = open(".", O_RDONLY | O_DIRECTORY);
    assert(cwd >= 0 && mkdtemp(dir) && !chdir(dir));
    assert(!mkdir("nested", 0700) && !symlink("..", "escape"));
    FILE *f = fopen("한글.txt", "wb");
    assert(f && fwrite("abc", 1, 3, f) == 3 && !fclose(f));
    f = fopen("nested/payload.bin", "wb");
    assert(f && !fclose(f));
    check_names();
    check_search();
    check_cwd();
    assert(!unlink("한글.txt") && !unlink("nested/payload.bin") && !rmdir("nested"));
    assert(!unlink("escape") && !fchdir(cwd) && !close(cwd) && !rmdir(dir));
    puts("PASS: guest Unicode directory searches, metadata, handle lifetime and current directory");
    return 0;
}
