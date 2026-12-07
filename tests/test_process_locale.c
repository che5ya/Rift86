#include "process_locale.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { BASE = 0x400000, BUFFER_RVA = 65 };
static uint8_t ram[300];
static R86PeImage image = {.base = BASE, .bytes = ram, .size = sizeof ram,
                           .code_rva = 220, .code_size = 16};
static R86Process process = {.image = &image};
static R86PlatformBridge bridge = {.process = &process};

static uint32_t call(const char *name, unsigned n, int status)
{
    const char *dll = !strcmp(name, "GetKeyboardLayout") ? "user32.dll" : "kernel32.dll";
    if (!strcmp(name, "TranslateCharsetInfo")) dll = "gdi32.dll";
    R86ProcessImport s = {dll, name};
    uint32_t argc = 4, result = 0;
    assert(r86_locale_supported(&s));
    assert(r86_locale_dispatch(&bridge, &s, BASE, &argc, &result) == status);
    assert(argc == n);
    return result;
}

static void check_pages(void)
{
    r86_put_u32(ram, 65001);
    r86_put_u32(ram + 4, BASE + BUFFER_RVA);
    memset(ram + BUFFER_RVA - 1, 0xcc, 22);
    assert(call("IsValidCodePage", 1, 1));
    assert(call("GetCPInfo", 2, 1));
    assert(pe_u32(ram + BUFFER_RVA) == 4 && ram[BUFFER_RVA + 4] == '?');
    for (unsigned i = 6; i < 18; ++i) assert(!ram[BUFFER_RVA + i]);
    assert(ram[BUFFER_RVA - 1] == 0xcc && ram[BUFFER_RVA + 20] == 0xcc);
    r86_put_u32(ram + 4, BASE + 216);
    assert(call("GetCPInfo", 2, -1) == BASE + 216);
    r86_put_u32(ram, 0xfffffffe);
    r86_put_u32(ram + 4, BASE + BUFFER_RVA);
    assert(!call("IsValidCodePage", 1, 1) && !call("GetCPInfo", 2, 1));
    assert(bridge.last_error == 87);
    r86_put_u32(ram, 1252);
    r86_put_u32(ram + 4, 0x81);
    assert(!call("IsDBCSLeadByteEx", 2, 1));
#ifdef _WIN32
    r86_put_u32(ram, 949);
    r86_put_u32(ram + 4, 0xc7);
    assert(call("IsDBCSLeadByteEx", 2, 1) == (IsDBCSLeadByteEx(949, 0xc7) != FALSE));
#endif
}

static void check_locale(void)
{
    r86_put_u32(ram, 0);
    uint32_t layout = call("GetKeyboardLayout", 1, 1);
#ifdef _WIN32
    assert(layout == (uint32_t)(uintptr_t)GetKeyboardLayout(0));
#else
    assert(layout == 0x04090409);
#endif
    r86_put_u32(ram, 0x0409);
    r86_put_u32(ram + 4, 0x1004);
    r86_put_u32(ram + 8, 0);
    r86_put_u32(ram + 12, 0);
    assert(call("GetLocaleInfoA", 4, 1) == 5);
    r86_put_u32(ram + 8, BASE + BUFFER_RVA);
    r86_put_u32(ram + 12, 4);
    memset(ram + BUFFER_RVA, 0xcc, 11);
    assert(!call("GetLocaleInfoA", 4, 1) && bridge.last_error == 122 && ram[BUFFER_RVA] == 0xcc);
    r86_put_u32(ram + 12, 5);
    assert(call("GetLocaleInfoA", 4, 1) == 5 && !memcmp(ram + BUFFER_RVA, "1252", 5));
    assert(call("GetLocaleInfoW", 4, 1) == 5);
    const uint8_t expected[] = {'1',0,'2',0,'5',0,'2',0,0,0};
    assert(!memcmp(ram + BUFFER_RVA, expected, 10) && ram[BUFFER_RVA + 10] == 0xcc);
    r86_put_u32(ram + 4, 0x20001004);
    assert(call("GetLocaleInfoW", 4, 1) == 2 && pe_u32(ram + BUFFER_RVA) == 1252);
    assert(call("GetLocaleInfoA", 4, 1) == 4 && pe_u32(ram + BUFFER_RVA) == 1252);
    r86_put_u32(ram + 8, BASE + 298);
    assert(call("GetLocaleInfoA", 4, -1) == BASE + 298);
    R86ProcessImport s = {"USER32.dll", "GetCPInfo"};
    uint32_t argc = 0, value;
    assert(!r86_locale_supported(&s) && !r86_locale_dispatch(&bridge, &s, BASE, &argc, &value));
    s.dll = "KERNEL32.dll";
    assert(r86_locale_dispatch(&bridge, &s, BASE, &argc, &value) == -1 && value == BASE);
}

static void check_charset(void)
{
    const uint32_t source_rva = 169;
    r86_put_u32(ram + source_rva, 1);
    r86_put_u32(ram + source_rva + 4, 0);
    const uint32_t source[] = {0, 1252, BASE + source_rva};
    for (uint32_t flag = 1; flag <= 3; ++flag) {
        memset(ram + BUFFER_RVA - 1, 0xcc, 34);
        r86_put_u32(ram, source[flag - 1]);
        r86_put_u32(ram + 4, BASE + BUFFER_RVA);
        r86_put_u32(ram + 8, flag);
        assert(call("TranslateCharsetInfo", 3, 1));
        assert(pe_u32(ram + BUFFER_RVA) == 0 && pe_u32(ram + BUFFER_RVA + 4) == 1252);
        assert(pe_u32(ram + BUFFER_RVA + 24) == 1 && !pe_u32(ram + BUFFER_RVA + 28));
        assert(ram[BUFFER_RVA - 1] == 0xcc && ram[BUFFER_RVA + 32] == 0xcc);
#ifdef _WIN32
        CHARSETINFO native = {0};
        DWORD bits[2] = {1, 0};
        DWORD *input = flag == 3 ? bits : (DWORD *)(uintptr_t)source[flag - 1];
        assert(TranslateCharsetInfo(input, &native, flag));
        assert(sizeof native == 32 && !memcmp(&native, ram + BUFFER_RVA, 32));
#endif
    }
    r86_put_u32(ram, BASE + sizeof ram - 4);
    assert(call("TranslateCharsetInfo", 3, -1) == BASE + sizeof ram - 4);
    r86_put_u32(ram, 1252);
    r86_put_u32(ram + 8, 2);
    r86_put_u32(ram + 4, BASE + 216);
    assert(call("TranslateCharsetInfo", 3, -1) == BASE + 216);
    r86_put_u32(ram + 4, BASE + BUFFER_RVA);
    r86_put_u32(ram + 8, 0xabcdef);
    memset(ram + BUFFER_RVA, 0xaa, 32);
    assert(!call("TranslateCharsetInfo", 3, 1) && ram[BUFFER_RVA] == 0xaa);
    r86_put_u32(ram, 0);
    r86_put_u32(ram + 8, 2);
#ifdef _WIN32
    CHARSETINFO control = {0};
    assert(call("TranslateCharsetInfo", 3, 1) == (TranslateCharsetInfo(NULL, &control, TCI_SRCCODEPAGE) != 0));
#else
    assert(!call("TranslateCharsetInfo", 3, 1) && ram[BUFFER_RVA] == 0xaa);
#endif
}

static void check_string_type(void)
{
    enum { INPUT = 115, OUTPUT = 143 };
    static const uint8_t text[] = {'A',0, 'z',0, '7',0, ' ',0, 0x5c,0xd5, 0,0};
    static const unsigned masks[] = {0x181, 0x102, 0x84, 0x48, 0x100, 0x20};
    memcpy(ram + INPUT, text, sizeof text);
    memset(ram + OUTPUT - 1, 0xcc, 14);
    r86_put_u32(ram, 1);
    r86_put_u32(ram + 4, BASE + INPUT);
    r86_put_u32(ram + 8, (uint32_t)-2); /* Any negative length includes the NUL. */
    r86_put_u32(ram + 12, BASE + OUTPUT);
    assert(call("GetStringTypeW", 4, 1) == 1);
    for (unsigned i = 0; i < sizeof masks / sizeof masks[0]; ++i)
        assert((pe_u16(ram + OUTPUT + i * 2) & masks[i]) == masks[i]);
    assert(ram[OUTPUT - 1] == 0xcc && ram[OUTPUT + sizeof text] == 0xcc);

    r86_put_u32(ram + 12, BASE + INPUT);
    assert(!call("GetStringTypeW", 4, 1) && bridge.last_error == 87);
    assert(!memcmp(ram + INPUT, text, sizeof text));
    r86_put_u32(ram + 12, BASE + 216); /* Overlap the code window. */
    assert(call("GetStringTypeW", 4, -1) == BASE + 216);
    r86_put_u32(ram + 12, BASE + OUTPUT);
    r86_put_u32(ram + 4, BASE + sizeof ram - 3);
    memset(ram + sizeof ram - 3, 0xa5, 3);
    assert(call("GetStringTypeW", 4, -1) == BASE + sizeof ram - 3);
}

int main(void)
{
    check_pages();
    check_locale();
    check_charset();
    check_string_type();
    puts("PASS: guest code-page tables, keyboard layout, locale data and GDI charset translation");
    return 0;
}
