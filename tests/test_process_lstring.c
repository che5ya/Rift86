#include "process_lstring.h"
#include "pe_bytes.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define BASE UINT32_C(0x400000)
static uint8_t ram[256];
static R86Process process;
static uint32_t value;

static int invoke(const char *name, unsigned expected, uint32_t a, uint32_t b, uint32_t n)
{
    r86_put_u32(ram, a); r86_put_u32(ram+4, b); r86_put_u32(ram+8, n);
    uint32_t argc = 8;
    int r = r86_lstring_dispatch(&process, name, BASE, &argc, &value);
    assert(argc == expected);
    return r;
}

static void narrow(void)
{
    memcpy(ram+40, "App", 4); memcpy(ram+48, "app", 4);
    assert(invoke("lstrlenA",1,BASE+40,0,0) && value == 3);
    assert(invoke("lstrcmpA",2,BASE+40,BASE+48,0) && value != 0);
    assert(invoke("lstrcmpiA",2,BASE+40,BASE+48,0) && !value);
    assert(invoke("lstrcpyA",2,BASE+64,BASE+40,0) && value == BASE+64);
    assert(invoke("lstrcatA",2,BASE+64,BASE+48,0) && value == BASE+64 && !strcmp((char *)ram+64,"Appapp"));
    ram[86] = 0xac;
    assert(invoke("lstrcpynA",3,BASE+84,BASE+40,2) && value == BASE+84);
    assert(ram[84] == 'A' && !ram[85] && ram[86] == 0xac);
    ram[255] = 'X';
    assert(invoke("lstrcpynA",3,BASE+84,BASE+255,2) && value == BASE+84 && ram[84] == 'X');
    assert(invoke("lstrcpyA",2,BASE+84,BASE+255,0) && !value && ram[84] == 'X');
    assert(invoke("lstrcatA",2,BASE+255,BASE+40,0) && !value && ram[255] == 'X');
    assert(invoke("lstrcpynA",3,BASE+255,0,0) && value == BASE+255 && ram[255] == 'X');
}

static void wide(void)
{
    /* Unaligned UTF-16 input: 한 followed by U+1F642 (a surrogate pair). */
    const uint8_t text[] = {0x5c,0xd5,0x3d,0xd8,0x42,0xde,0,0};
    memcpy(ram+35,text,sizeof text); memcpy(ram+48,"G\0\0\0",4); memcpy(ram+54,"g\0\0\0",4);
    assert(invoke("lstrlenW",1,BASE+35,0,0) && value == 3);
    assert(invoke("lstrlenW",1,0,0,0) && !value);
    assert(invoke("lstrcmpW",2,BASE+48,BASE+54,0) && value != 0);
    assert(invoke("lstrcmpiW",2,BASE+48,BASE+54,0) && !value);
    assert(invoke("lstrcpyW",2,BASE+89,BASE+35,0) && value == BASE+89 && !memcmp(ram+89,text,8));
    assert(invoke("lstrcatW",2,BASE+89,BASE+48,0) && value == BASE+89 && pe_u16(ram+95)=='G' && !pe_u16(ram+97));
    assert(invoke("lstrcpynW",3,BASE+109,BASE+35,2) && value == BASE+109 && pe_u16(ram+109) == 0xd55c && !pe_u16(ram+111));
    ram[254]='Q'; ram[255]=0;
    assert(invoke("lstrcpynW",3,BASE+115,BASE+254,2) && value == BASE+115 && pe_u16(ram+115)=='Q' && !pe_u16(ram+117));
    assert(invoke("lstrcpyW",2,BASE+192,BASE+35,0) && !value && !ram[192]);
    assert(invoke("lstrcpynW",3,BASE+115,0,1) && value == BASE+115 && !pe_u16(ram+115));
}

int main(void)
{
    R86PeImage image = {.bytes=ram,.size=sizeof ram,.base=BASE,.code_rva=192,.code_size=8};
    process.image=&image;
    narrow(); wide();
    assert(!r86_lstring_supported("lstrcpyNW"));
    uint32_t missing=0;
    assert(r86_lstring_dispatch(&process,"lstrlenW",BASE+255,&missing,&value) == -1 && value == BASE+255);
    puts("PASS: ANSI/UTF-16 KERNEL32 string lengths, comparisons, bounded copies and concatenation");
    return 0;
}
