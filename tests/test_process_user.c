/* Guest stdcall frame, Unicode casing, DBCS cursor positions and failed spans. */
#include "process_user.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static const uint32_t base = 0x400000;
static uint8_t memory[128];
static R86PeImage image = {.base = 0x400000, .bytes = memory, .size = sizeof memory,
                           .code_rva = 96, .code_size = 12};
static R86Process process = {.image = &image};

static uint32_t invoke(const char *name, uint32_t words, int expected)
{
    uint32_t argc = 7, value = 0;
    assert(r86_user_dispatch(&process, name, base, &argc, &value) == expected);
    assert(argc == words);
    return value;
}

static void test_upper(void)
{
    /* A low-word argument is a single WCHAR, not a guest pointer. */
    r86_put_u32(memory, 0xe9);
    assert(invoke("CharUpperW", 1, 1) == 0xc9);
    const uint8_t mixed[] = {'q',0, 0xe9,0, 0x5c,0xd5, 0,0, 'z',0};
    const uint8_t upper[] = {'Q',0, 0xc9,0, 0x5c,0xd5, 0,0, 'z',0};
    memcpy(memory + 25, mixed, sizeof mixed);
    r86_put_u32(memory, base + 25);
    assert(invoke("CharUpperW", 1, 1) == base + 25);
    assert(!memcmp(memory + 25, upper, sizeof upper));

    r86_put_u32(memory, base + 96);
    memcpy(memory + 96, mixed, sizeof mixed);
    assert(invoke("CharUpperW", 1, -1) == base + 96);
    assert(!memcmp(memory + 96, mixed, sizeof mixed));
    memory[126] = 'a'; memory[127] = 0;
    r86_put_u32(memory, base + 126);
    assert(invoke("CharUpperW", 1, -1) == base + 128 && memory[126] == 'a');
}

static void test_key_case(void)
{
    const uint16_t samples[] = {'+', 'A', 0xc9, 0xe9, 0xd55c};
    const uint32_t upper[] = {0, 1, 1, 0, 0};
    for (unsigned i = 0; i < sizeof samples / sizeof samples[0]; ++i) {
        r86_put_u32(memory, samples[i]);
        assert(invoke("IsCharUpperW", 1, 1) == upper[i]);
    }
    r86_put_u32(memory, 0xc9);
    assert(invoke("CharLowerW", 1, 1) == 0xe9);
}

static void test_previous(void)
{
    const uint8_t dbcs[] = {'x', 0x81, 0x81, 'z', 0};
    memcpy(memory + 48, dbcs, sizeof dbcs);
    r86_put_u32(memory, 932);
    r86_put_u32(memory + 4, base + 48);
    r86_put_u32(memory + 8, base + 51);
    assert(invoke("CharPrevExA", 4, 1) == base + 49);
    r86_put_u32(memory, 1252);
    assert(invoke("CharPrevExA", 4, 1) == base + 50);
    r86_put_u32(memory + 8, base + 48);
    assert(invoke("CharPrevExA", 4, 1) == base + 48);
    r86_put_u32(memory + 8, base + 256);
    assert(invoke("CharPrevExA", 4, -1) == base + 48);
    uint32_t argc = 3, va = 0;
    assert(r86_user_dispatch(&process, "CharPrevExA", base, &argc, &va) == -1 && va == base);
    assert(r86_user_dispatch(&process, "not_exported", base, &argc, &va) == 0);
}

static void test_wide_navigation(void)
{
    const uint32_t start = base + 31; /* Unaligned guest UTF-16 is copied for USER32. */
    const uint16_t text[] = {0xd55c, 0xae00, 'a', 0x0301, 0xd83d, 0xde00, 0};
    for (unsigned i = 0; i < sizeof text / sizeof text[0]; ++i) {
        memory[31 + i * 2] = (uint8_t)text[i];
        memory[32 + i * 2] = (uint8_t)(text[i] >> 8);
    }
    assert(r86_user_supported("CharNextW") && r86_user_supported("CharPrevW"));
    assert(!r86_user_supported("CharLowerBuffW"));
    for (unsigned i = 0; i < sizeof text / sizeof text[0]; ++i) {
#ifdef _WIN32
        WCHAR native[sizeof text / sizeof text[0]];
        memcpy(native, text, sizeof text);
        unsigned next = (unsigned)(CharNextW(native + i) - native);
        unsigned prev = (unsigned)(CharPrevW(native, native + i) - native);
#else
        const unsigned forward[] = {1, 2, 4, 4, 5, 6, 6};
        const unsigned backward[] = {0, 0, 1, 2, 2, 4, 5};
        unsigned next = forward[i], prev = backward[i];
#endif
        r86_put_u32(memory, start + 2 * i);
        assert(invoke("CharNextW", 1, 1) == start + 2 * next);
        r86_put_u32(memory, start);
        r86_put_u32(memory + 4, start + 2 * i);
        assert(invoke("CharPrevW", 2, 1) == start + 2 * prev);
    }
    r86_put_u32(memory + 4, start + 1);
    assert(invoke("CharPrevW", 2, -1) == start + 1);
    r86_put_u32(memory + 4, start + 14);
    assert(invoke("CharPrevW", 2, -1) == start + 14);
    memory[126] = 'q'; memory[127] = 0;
    r86_put_u32(memory, base + 126);
    assert(invoke("CharNextW", 1, -1) == base + 128);
    r86_put_u32(memory, 0);
    assert(invoke("CharNextW", 1, -1) == 0);
}

int main(void)
{
    test_upper();
    test_key_case();
    test_previous();
    test_wide_navigation();
    puts("PASS: process USER32 Unicode casing and multibyte navigation");
    return 0;
}
