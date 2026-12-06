#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "process_ini.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

enum { BASE = 0x400000, APP = 40, KEY = 100, DEF = 160, FILE_RVA = 200, BUFFER = 400 };
static uint8_t ram[1024];
static R86PeImage image = {.base = BASE, .bytes = ram, .size = sizeof ram};
static R86Process process = {.image = &image};
static R86PlatformBridge platform = {.process = &process};
static const char file_name[] = "rift86-fixture.ini";

static void wide(unsigned offset, const char *s)
{
    do {
        ram[offset++] = (uint8_t)*s;
        ram[offset++] = 0;
    } while (*s++);
}

static void arg(unsigned i, uint32_t value) { r86_put_u32(ram + 4 * i, value); }

static uint32_t run(const char *api, unsigned words)
{
    uint32_t argc = 7, value;
    assert(r86_ini_supported(api));
    assert(r86_ini_dispatch(&platform, api, BASE, &argc, &value) == 1 && argc == words);
    return value;
}

static uint32_t section(unsigned cap, uint32_t path)
{
    arg(0, BASE + APP); arg(1, BASE + BUFFER); arg(2, cap); arg(3, path);
    memset(ram + BUFFER, 0xcc, 100);
    return run("GetPrivateProfileSectionW", 4);
}

static uint32_t string(uint32_t app, uint32_t key, unsigned cap)
{
    arg(0, app); arg(1, key); arg(2, BASE + DEF);
    arg(3, BASE + BUFFER); arg(4, cap); arg(5, BASE + FILE_RVA);
    memset(ram + BUFFER, 0xcc, 100);
    return run("GetPrivateProfileStringW", 6);
}

static uint32_t number(void)
{
    arg(0, BASE + APP); arg(1, BASE + KEY); arg(2, 1234); arg(3, BASE + FILE_RVA);
    return run("GetPrivateProfileIntW", 4);
}

static void expect(const char *list, size_t n)
{
    for (size_t i = 0; i < n; ++i) assert(pe_u16(ram + BUFFER + 2 * i) == (uint8_t)list[i]);
}

static void check_missing(void)
{
    wide(APP, "Settings2"); wide(KEY, "Size"); wide(DEF, "fallback   ");
    wide(FILE_RVA, "");
    assert(!section(8, BASE + FILE_RVA) && platform.last_error == 2);
    expect("\0\0", 2); assert(ram[BUFFER + 4] == 0xcc);
    assert(!section(1, 0) && !pe_u16(ram + BUFFER) && ram[BUFFER + 2] == 0xcc);
    wide(FILE_RVA, "missing.ini");
    assert(!section(8, BASE + FILE_RVA) && platform.last_error == 2);
    assert(string(BASE + APP, BASE + KEY, 20) == 8);
    expect("fallback", 9);
    assert(number() == 1234);
}

static void write_ascii(void)
{
    FILE *f = fopen(file_name, "wb");
    const char *ini = ";header\r\n[General]\r\nQuantity=0x10\r\nLabel=\"hello\"\r\nBare\r\n[Next]\r\nUnused=ok\r\n";
    assert(f && fwrite(ini, 1, strlen(ini), f) == strlen(ini) && !fclose(f));
}

static void check_file(void)
{
    static const char full[] = "Quantity=0x10\0Label=\"hello\"\0Bare\0";
    write_ascii(); wide(FILE_RVA, file_name); wide(APP, "gENERAL");
    assert(section(49, BASE + FILE_RVA) == sizeof full - 1 && !platform.last_error);
    expect(full, sizeof full);
    assert(section(7, BASE + FILE_RVA) == 5); expect("Quant\0\0", 7);
    assert(ram[BUFFER + 14] == 0xcc);
    assert(string(BASE + APP, 0, 30) == 15); expect("Quantity\0Label\0\0", 16);
    assert(string(0, 0, 30) == 13); expect("General\0Next\0\0", 14);
    wide(KEY, "lAbEl"); assert(string(BASE + APP, BASE + KEY, 10) == 5); expect("hello", 6);
    assert(string(BASE + APP, BASE + KEY, 3) == 2); expect("he", 3);
    wide(KEY, "quantity"); assert(number() == 16);
    wide(APP, "Empty"); assert(!section(8, BASE + FILE_RVA)); expect("\0\0", 2);
#ifdef _WIN32
    WCHAR path[MAX_PATH], actual[64];
    assert(GetFullPathNameW(L"rift86-fixture.ini", MAX_PATH, path, NULL));
    DWORD n = GetPrivateProfileSectionW(L"General", actual, 64, path);
    wide(APP, "General"); assert(section(49, BASE + FILE_RVA) == n);
    for (DWORD i = 0; i <= n; ++i) assert(actual[i] == pe_u16(ram + BUFFER + 2 * i));
#endif
}

static void check_unicode(void)
{
    FILE *f = fopen(file_name, "wb");
    /* UTF-16LE BOM and 한글 value. */
    const uint8_t doc[] = {0xff,0xfe,'[',0,'G',0,']',0,'\n',0,'A',0,'=',0,0x5c,0xd5,0x00,0xae,'\n',0};
    assert(f && fwrite(doc, 1, sizeof doc, f) == sizeof doc && !fclose(f));
    wide(APP, "G"); wide(KEY, "A");
    assert(string(BASE + APP, BASE + KEY, 10) == 2);
    assert(pe_u16(ram + BUFFER) == 0xd55c && pe_u16(ram + BUFFER + 2) == 0xae00);
    assert(!pe_u16(ram + BUFFER + 4));
}

static void check_faults(void)
{
    arg(0, BASE + APP); arg(1, BASE + 1022); arg(2, 3); arg(3, BASE + FILE_RVA);
    uint32_t argc = 4, value;
    assert(r86_ini_dispatch(&platform, "GetPrivateProfileSectionW", BASE, &argc, &value) == -1 && value == BASE + 1022);
    arg(1, BASE + BUFFER); arg(3, BASE + 1023);
    assert(r86_ini_dispatch(&platform, "GetPrivateProfileSectionW", BASE, &argc, &value) == -1 && value == BASE + 1023);
    wide(FILE_RVA, "..\\outside.ini");
    assert(!section(8, BASE + FILE_RVA));
    assert(platform.last_error && !pe_u16(ram + BUFFER));
    assert(!r86_ini_supported("WritePrivateProfileSectionW"));
}

int main(void)
{
#ifdef _WIN32
    WCHAR initial[MAX_PATH], tmp[MAX_PATH], dir[MAX_PATH];
    assert(GetCurrentDirectoryW(MAX_PATH, initial) && GetTempPathW(MAX_PATH, tmp));
    assert(GetTempFileNameW(tmp, L"r86", 0, dir) && DeleteFileW(dir));
    assert(CreateDirectoryW(dir, NULL) && SetCurrentDirectoryW(dir));
#else
    char initial[4096], dir[] = "/tmp/rift86-profile-XXXXXX";
    assert(getcwd(initial, sizeof initial) && mkdtemp(dir) && !chdir(dir));
#endif
    check_missing(); check_file(); check_unicode(); check_faults();
    assert(!remove(file_name));
#ifdef _WIN32
    assert(SetCurrentDirectoryW(initial) && RemoveDirectoryW(dir));
#else
    assert(!chdir(initial) && !rmdir(dir));
#endif
    puts("PASS: rooted INI section lists, values, integers, empty profiles and bounds");
    return 0;
}
