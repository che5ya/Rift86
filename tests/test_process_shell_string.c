#include "process_shell_string.h"
#include "pe_bytes.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define BASE UINT32_C(0x400000)
static uint8_t ram[256];
static R86Process process;
static uint32_t value;

static int call(const char *name, uint32_t first, uint32_t second, uint32_t last, unsigned count)
{
    r86_put_u32(ram, first);
    r86_put_u32(ram + 4, second);
    r86_put_u32(ram + 8, last);
    uint32_t available = 12;
    int ret = r86_shell_string_dispatch(&process, name, BASE, &available, &value);
    assert(available == count);
    return ret;
}

static void put(size_t off, const uint16_t *units, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        ram[off + 2*i] = (uint8_t)units[i];
        ram[off + 2*i + 1] = (uint8_t)(units[i] >> 8);
    }
}

int main(void)
{
    R86PeImage image = {.bytes=ram, .size=sizeof ram, .base=BASE, .code_rva=192, .code_size=16};
    process.image = &image;
    put(33, (uint16_t[]){'A','b',0xd55c,0}, 4);
    put(49, (uint16_t[]){'a','b',0xae00,0}, 4);
    assert(call("StrCmpNIW", BASE+33, BASE+49, 2, 3) == 1 && !value);
    assert(call("StrCmpIW", BASE+33, BASE+33, 0, 2) == 1 && !value);
    assert(call("StrCmpW", BASE+33, BASE+33, 0, 2) == 1 && !value);
    assert(call("StrChrW", BASE+33, 0xd55c, 0, 2) == 1 && value == BASE+37);
    assert(call("StrChrIW", BASE+33, 'B', 0, 2) == 1 && value == BASE+35);
    assert(call("StrChrIW", BASE+33, 'X', 0, 2) == 1 && !value);
    put(135, (uint16_t[]){'B',0xd55c,0}, 3);
    assert(call("StrStrW", BASE+33, BASE+135, 0, 2) == 1 && !value);
    assert(call("StrStrIW", BASE+33, BASE+135, 0, 2) == 1 && value == BASE+35);
    assert(call("StrStrW", BASE+33, BASE+37, 0, 2) == 1 && value == BASE+37);
    put(65, (uint16_t[]){' ',0xd55c,' ',0xae00,'"',0}, 6);
    put(95, (uint16_t[]){'"',' ',0}, 3);
    assert(call("StrTrimW", BASE+65, BASE+95, 0, 2) == 1 && value);
    assert(pe_u16(ram+65) == 0xd55c && pe_u16(ram+67) == ' ' && pe_u16(ram+69)==0xae00 && !pe_u16(ram+71));
    assert(call("StrTrimW", BASE+65, BASE+95, 0, 2) == 1 && !value);
    assert(call("StrCpyNW", BASE+109, BASE+65, 3, 3) == 1 && value == BASE+109);
    assert(pe_u16(ram+109) == 0xd55c && pe_u16(ram+111) == ' ' && !pe_u16(ram+113));
    put(254, (uint16_t[]){'a'}, 1);
    assert(call("StrCmpNIW", BASE+254, BASE+49, 1, 3) == 1 && !value);
    assert(call("StrCpyNW", BASE+120, BASE+254, 2, 3) == 1 && pe_u16(ram+120) == 'a' && !pe_u16(ram+122));
    assert(call("StrCpyNW", BASE+120, BASE+254, 3, 3) == -1 && value == BASE+256);
    assert(call("StrCpyNW", BASE+192, BASE+65, 2, 3) == -1 && value == BASE+192);
    assert(call("StrChrW", BASE+255, 'A', 0, 2) == -1 && value == BASE+255);
    puts("PASS: SHLWAPI UTF-16 comparisons, guest character pointers, bounded copy and trim");
    return 0;
}
