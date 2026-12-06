#include "process_shell.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum { BASE = 0x400000, A = BASE + 64, B = BASE + 640 };
static uint8_t ram[1300];
static R86PeImage image = {.base = BASE, .bytes = ram, .size = sizeof ram,
                           .code_rva = 1200, .code_size = 12};
static R86Process process = {.image = &image};

static void put(uint32_t va, const wchar_t *s)
{
    uint8_t *p = ram + (va-BASE);
    do {
        p[0] = (uint8_t)*s; p[1] = (uint8_t)(*s >> 8);
        p += 2;
    } while (*s++);
}

static void check(uint32_t va, const wchar_t *s)
{
    const uint8_t *p = ram + (va-BASE);
    do { assert(pe_u16(p) == *s); p += 2; } while (*s++);
}

static uint32_t invoke(const char *name, unsigned words, int status)
{
    uint32_t argc = 6, result = 42;
    assert(r86_shell_dispatch(&process, name, BASE, &argc, &result) == status);
    assert(argc == words);
    return result;
}

static void args(uint32_t a, uint32_t b)
{
    r86_put_u32(ram, a);
    r86_put_u32(ram + 4, b);
}

static void test_paths(void)
{
    put(A, L"C:\\dir\\\ud55c\uae00.txt");
    args(A, 0);
    assert(invoke("PathFindFileNameW", 1, 1) == A + 14);
    assert(invoke("PathFindExtensionW", 1, 1) == A + 18);
    assert(invoke("PathGetDriveNumberW", 1, 1) == 2);
    assert(invoke("PathIsRelativeW", 1, 1) == 0);
    assert(invoke("PathRemoveFileSpecW", 1, 1) == 1); check(A, L"C:\\dir");
    assert(invoke("PathRemoveFileSpecW", 1, 1) == 1); check(A, L"C:\\");
    assert(invoke("PathIsRootW", 1, 1) == 1);
    assert(invoke("PathRemoveFileSpecW", 1, 1) == 0); check(A, L"C:\\");
    put(A, L"notepad2.ini"); assert(invoke("PathIsRelativeW", 1, 1) == 1);
    put(A, L"R:\\work\\file.txt");
    assert(invoke("PathStripToRootW", 1, 1)); check(A, L"R:\\");
    assert(invoke("PathStripToRootW", 1, 1)); check(A, L"R:\\");
    put(A, L"\\\\server\\share\\nested\\file");
    assert(invoke("PathStripToRootW", 1, 1)); check(A, L"\\\\server\\share");
    put(A, L"relative\\file"); assert(!invoke("PathStripToRootW", 1, 1));
    put(A, L"\\\\server\\share"); assert(invoke("PathIsUNCW", 1, 1) == 1);
    put(A, L"\"a b\""); invoke("PathUnquoteSpacesW", 1, 1); check(A, L"a b");
    invoke("PathQuoteSpacesW", 1, 1); check(A, L"\"a b\"");
}

static void test_build(void)
{
    put(A, L"C:\\dir"); put(B, L".\\child\\..\\a.exe"); args(A, B);
    assert(invoke("PathAppendW", 2, 1) == 1); check(A, L"C:\\dir\\a.exe");
    put(B, L".ini");
    assert(invoke("PathRenameExtensionW", 2, 1) == 1); check(A, L"C:\\dir\\a.ini");
    put(A, L"C:\\dir\\.\\child\\..\\doc.txt");
    args(A, A); /* Guest input aliases the destination. */
    assert(invoke("PathCanonicalizeW", 2, 1) == 1); check(A, L"C:\\dir\\doc.txt");
}

static void test_faults(void)
{
    const uint32_t code = BASE + image.code_rva;
    put(code, L"\\a"); args(code, 0);
    assert(invoke("PathRemoveFileSpecW", 1, -1) == code); check(code, L"\\a");
    const uint32_t end = BASE + sizeof ram;
    ram[sizeof ram - 2] = 'x';
    args(end - 2, 0); assert(invoke("PathFindFileNameW", 1, -1) == end);
    args(A, end); put(A, L"file"); assert(invoke("PathAppendW", 2, -1) == end); check(A, L"file");
    uint32_t count = 1, result = 0;
    assert(r86_shell_dispatch(&process, "PathAppendW", BASE, &count, &result) == -1 && result == BASE);
    assert(r86_shell_supported("PathFindFileNameW") && !r86_shell_supported("PathInvented"));
}

int main(void)
{
    test_paths(); test_build(); test_faults();
    puts("PASS: bounded SHLWAPI paths, pointer results, aliases and faults");
    return 0;
}
