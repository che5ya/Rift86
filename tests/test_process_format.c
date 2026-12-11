#include "process_format.h"
#include "pe_bytes.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { BASE = 0x400000, ARGS = 24, FMT = 96, TEXT = 512, DEST = 1152 };
static uint8_t ram[2048];
static const R86PeImage image = {.bytes=ram,.base=BASE,.size=sizeof ram,.code_rva=8,.code_size=8};
static R86Process process = {.image=&image};
static uint32_t value;

static void narrow_wide(unsigned offset, const char *s)
{
    for (;;) {
        ram[offset++] = (uint8_t)*s;
        ram[offset++] = 0;
        if (!*s++) break;
    }
}

static void argument(unsigned i, uint32_t v)
{
    r86_put_u32(ram + ARGS + i * 4, v);
}

static int invoke(const char *name, uint32_t words, uint32_t cleanup)
{
    int result = r86_format_dispatch(&process, name, BASE + ARGS, &words, &value);
    assert(words == cleanup);
    return result;
}

static void test_encoding_label(void)
{
    argument(0, BASE + DEST);
    argument(1, BASE + FMT);
    narrow_wide(FMT, " (%i)");
    argument(2, 949);
    assert(invoke("wsprintfW", 3, 0) == 1 && value == 6);
    narrow_wide(TEXT, " (949)");
    assert(!memcmp(ram + DEST, ram + TEXT, 14));
#ifdef _WIN32
    WCHAR native[32];
    assert(wsprintfW(native, L" (%i)", 949) == 6 && !memcmp(native, ram + DEST, 14));
#endif
}

static void test_strings_and_numbers(void)
{
    narrow_wide(FMT, "%-5.2s/%%/%i/%u/%03X/%lc");
    static const uint8_t hangul[] = {0x5c,0xd5,0x00,0xae,0x20,0x00,0,0};
    memcpy(ram + TEXT, hangul, sizeof hangul);
    argument(2, BASE + ARGS + 32); /* wvsprintfW receives a pointer to its x86 va_list. */
    argument(8, BASE + TEXT);
    argument(9, UINT32_C(0x80000000));
    argument(10, UINT32_MAX);
    argument(11, 10);
    argument(12, 0xad6d);
    assert(invoke("wvsprintfW", 3, 3) == 1);
    assert(!memcmp(ram + DEST, hangul, 4));
    narrow_wide(TEXT, "   /%/-2147483648/4294967295/00A/");
    size_t n = strlen("   /%/-2147483648/4294967295/00A/");
    assert(!memcmp(ram + DEST + 4, ram + TEXT, n * 2));
    assert(pe_u16(ram + DEST + 4 + n * 2) == 0xad6d && value == n + 3);
    assert(!pe_u16(ram + DEST + 6 + n * 2));
    strcpy((char *)ram + FMT, "\\u%04X");
    argument(2, 0xad6d);
    assert(invoke("wsprintfA", 3, 0) == 1 && value == 6 && !strcmp((char *)ram + DEST, "\\uAD6D"));
}

static void test_faults(void)
{
    argument(0, BASE + DEST);
    narrow_wide(FMT, "%s");
    argument(2, 0xdead);
    assert(invoke("wsprintfW", 3, 0) == -1 && value == 0xdead);
    argument(2, BASE + TEXT);
    assert(invoke("wsprintfW", 2, 0) == -1 && value == BASE + ARGS + 8);
    narrow_wide(FMT, "%d");
    argument(0, BASE + 8);
    assert(invoke("wsprintfW", 3, 0) == -1 && value == BASE + 8);
    argument(0, BASE + DEST);
    narrow_wide(FMT, "%n"); /* No arbitrary write via a foreign conversion. */
    uint8_t before = ram[DEST];
    assert(invoke("wsprintfW", 3, 0) == 0 && ram[DEST] == before);
    assert(!r86_format_supported("wvsprintfA"));
}

static void test_line_number(void)
{
    strcpy((char *)ram + FMT, "%d   ");
    argument(0, BASE + DEST);
    argument(1, BASE + FMT);
    argument(2, 123);
    assert(invoke("sprintf", 3, 0) == 1 && value == 6);
    assert(!strcmp((char *)ram + DEST, "123   "));
}

int main(void)
{
    test_encoding_label();
    test_strings_and_numbers();
    test_faults();
    test_line_number();
    puts("PASS: USER32 x86 formatting, va_list, cdecl cleanup and guest address checks");
    return 0;
}
