/* Guest stdcall frame, Unicode casing, DBCS cursor positions and failed spans. */
#include "process_user.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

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

int main(void)
{
    test_upper();
    test_previous();
    puts("PASS: process USER32 Unicode casing and multibyte navigation");
    return 0;
}
