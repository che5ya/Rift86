#include "process_icons.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BASE = 0x400000, ARGS = 0x40, ROOT = 0x400, GROUP = 192, ICON = 256, DIB_BYTES = 1128 };
static uint8_t ram[8192];
static R86PeImage image = {.bytes=ram,.base=BASE,.image_size=sizeof ram,.size=sizeof ram,
                           .resource_rva=ROOT,.resource_size=2000};
static R86Process process = {.image=&image};
static R86PlatformBridge platform = {.image=&image,.process=&process};
static R86IconBridge bridge = {.platform=&platform};

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static void entry(unsigned dir, unsigned index, unsigned id, unsigned to, int child)
{
    uint8_t *root = ram + ROOT;
    put16(root + dir + 14, index+1);
    r86_put_u32(root + dir + 16 + index*8, id);
    r86_put_u32(root + dir + 20 + index*8, to | (child ? UINT32_C(0x80000000) : 0));
}

static void make_icon(void)
{
    entry(0, 0, 3, 32, 1); entry(0, 1, 14, 56, 1);
    entry(32, 0, 7, 80, 1); entry(56, 0, 100, 104, 1);
    entry(80, 0, 0, 128, 0); entry(104, 0, 0, 144, 0);
    uint8_t *root = ram + ROOT, *group = root + GROUP, *dib = root + ICON;
    r86_put_u32(root + 128, ROOT + ICON); r86_put_u32(root + 132, DIB_BYTES);
    r86_put_u32(root + 144, ROOT + GROUP); r86_put_u32(root + 148, 20);
    put16(group+2, 1); put16(group+4, 1);
    group[6] = 16; group[7] = 16;
    put16(group+10, 1); put16(group+12, 32); r86_put_u32(group+14, DIB_BYTES); put16(group+18, 7);
    r86_put_u32(dib, 40); r86_put_u32(dib+4, 16); r86_put_u32(dib+8, 32);
    put16(dib+12, 1); put16(dib+14, 32);
    for (unsigned i = 0; i < 16*16; ++i) {
        dib[40+4*i] = 0x80;
        dib[40+4*i+3] = 0xff;
    }
}

static uint32_t invoke(const char *name, uint32_t a, uint32_t b)
{
    uint32_t words = !strcmp(name, "SetCursor") ? 1 : 2, argc = 10, result = 0;
    r86_put_u32(ram + ARGS, a); r86_put_u32(ram + ARGS + 4, b);
    assert(r86_icons_dispatch(&bridge, name, BASE + ARGS, &argc, &result) == 1 && argc == words);
    return result;
}

int main(void)
{
    uintptr_t native = 0;
    make_icon();
    uint32_t icon = invoke("LoadIconW", BASE, 100), arrow = invoke("LoadCursorW", 0, 32512);
    assert(icon && arrow && icon != arrow && arrow == invoke("LoadCursorW", 0, 32512));
    assert(icon == invoke("LoadIconW", BASE, 100) && r86_icons_host(&bridge, icon, 0, &native));
#ifdef _WIN32
    assert(native);
#endif
    assert(!r86_icons_host(&bridge, icon, 1, &native) && !native);
    uint32_t ibeam = invoke("LoadCursorW", 0, 32513);
    assert(ibeam && ibeam != arrow);
    invoke("SetCursor", arrow, 0);
    assert(invoke("SetCursor", ibeam, 0) == arrow && invoke("SetCursor", 0, 0) == ibeam);
    assert(!invoke("SetCursor", icon, 0) && platform.last_error == 6);
    assert(!invoke("LoadIconW", BASE, 999) && platform.last_error == 1814);
    assert(!invoke("LoadCursorW", 0, 99) && platform.last_error == 1814);
    r86_icons_close(&bridge);
    assert(!r86_icons_host(&bridge, icon, 0, &native));
    r86_put_u32(ram + ROOT + ICON + 4, 17);
    assert(!invoke("LoadIconW", BASE, 100) && platform.last_error == 1812);
    r86_put_u32(ram + ROOT + 148, 6); /* Truncated GRPICONDIR. */
    assert(!invoke("LoadIconW", BASE, 100) && platform.last_error == 1812);
    uint32_t argc = 2, result = 0;
    assert(r86_icons_dispatch(&bridge,"LoadCursorW",0x1234,&argc,&result) < 0 && result == 0x1234);
    r86_icons_close(&bridge);
    puts("PASS: checked module icon groups, shared stock cursors, SetCursor and opaque handle lifetime");
    return 0;
}
