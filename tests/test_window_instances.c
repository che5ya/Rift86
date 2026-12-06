#include "window_bridge.h"
#include "win86_adapter.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BASE = 0x400000, FRAME = 0, CODE = 0x80, WC = 0x100, EX = 0x140,
       NAME = 0x220, OTHER = 0x250, TITLE = 0x280, PROC = BASE + CODE };
static uint8_t ram[0x10000];
static R86PeImage image = {.base=BASE, .size=sizeof ram, .bytes=ram, .code_rva=CODE,
    .code_size=0x30, .process_size=sizeof ram};
static R86Process process = {.image=&image, .crt=BASE};
static R86WindowBridge bridge;
static uint32_t to_create[12], calls, parent, child, destruction[4], destroyed;

static void text_at(unsigned offset, const char *name)
{
    do { ram[offset++] = (uint8_t)*name; ram[offset++] = 0; } while (*name++);
}

static uint32_t invoke(const char *name, const uint32_t *args, unsigned words)
{
    for (unsigned i = 0; i < words; ++i) r86_put_u32(ram+4*i, args[i]);
    uint32_t count = 12, value = 42;
    assert(r86_window_named_dispatch(&bridge,name,BASE+FRAME,&count,&value) == 1);
    assert(count == words);
    return value;
}

/* Replace the interpreter entry at its C boundary to inspect every 32-bit
 * CREATESTRUCTW field. test_window_cli.py exercises the real x86 WNDPROC. */
int r86_win86_callback_ready(void) { return 1; }

R86Win86Outcome r86_win86_callback(uint32_t address, const uint32_t args[4])
{
    R86Win86Outcome out = {0};
    assert(args[0] && (address == PROC || address == PROC+4));
    if (args[1] == 0x81 || args[1] == 1) {
        const uint8_t *cs = r86_process_span(&process, args[3], 48, 0);
        const unsigned order[] = {11,10,9,8,7,6,5,4,3,2,1,0};
        assert(cs && args[2] == 0);
        for (unsigned i = 0; i < 12; ++i) assert(pe_u32(cs+4*i) == to_create[order[i]]);
        ++calls;
        out.cpu.eax = args[1] == 0x81;
    } else if (args[1] == 2 || args[1] == 0x82) {
        assert(destroyed < 4);
        destruction[destroyed++] = args[0];
    } else {
        assert(args[1] == 0x8104 && args[2] == 7 && args[3] == 8);
        out.cpu.eax = address == PROC+4 ? 29 : 13;
    }
    return out;
}

/* The independent icon bridge tests cover native ownership/kind checks. */
int r86_icons_host(const R86IconBridge *icons, uint32_t id, int cursor, uintptr_t *native)
{
    (void)icons;
    (void)cursor;
    *native = 0;
    return id == 0;
}

static void install_classes(void)
{
    text_at(NAME, "Rift86TestParent"); text_at(OTHER, "Rift86TestChild");
    text_at(TITLE, "test title");
    r86_put_u32(ram + WC, 8); /* CS_DBLCLKS */
    r86_put_u32(ram + WC+4, PROC); r86_put_u32(ram + WC+16, BASE);
    r86_put_u32(ram + WC+36, BASE+NAME);
    r86_put_u32(ram + EX, 48); r86_put_u32(ram + EX+8, PROC+4);
    r86_put_u32(ram + EX+16, 4); r86_put_u32(ram + EX+20, BASE);
    r86_put_u32(ram + EX+40, BASE+OTHER);
    r86_put_u32(ram + WC+24, 0x12345678); /* Foreign cursor handle. */
    assert(!invoke("RegisterClassW", (uint32_t[]){BASE+WC}, 1));
    r86_put_u32(ram + WC+24, 0);
    uint32_t a = invoke("RegisterClassW", (uint32_t[]){BASE+WC}, 1);
    uint32_t b = invoke("RegisterClassExW", (uint32_t[]){BASE+EX}, 1);
    assert(a && b && a != b && !invoke("RegisterClassExW", (uint32_t[]){BASE+EX}, 1));
    to_create[1] = a; to_create[2] = BASE+TITLE; to_create[3] = 0x80000000;
    to_create[6] = to_create[7] = 100; to_create[10] = BASE;
    parent = invoke("CreateWindowExW", to_create, 12);
    to_create[1] = BASE+OTHER; to_create[2] = 0; to_create[3] = 0x40000000;
    to_create[8] = parent; to_create[9] = 123; to_create[11] = BASE+NAME;
    child = invoke("CreateWindowExW", to_create, 12);
    assert(parent && child && child != parent && calls == 4);
}

int main(void)
{
    r86_window_bridge_init(&bridge, &image);
    bridge.process = &process;
    install_classes();
    assert(invoke("GetDlgCtrlID", &child, 1) == 123);
    assert(invoke("GetParent", &child, 1) == parent);
    assert(invoke("IsWindow", &parent, 1));
    assert(invoke("IsChild", (uint32_t[]){parent, child}, 2));
    assert(!invoke("IsChild", (uint32_t[]){child, parent}, 2));
    assert(invoke("SendMessageW", (uint32_t[]){parent,0x8104,7,8}, 4) == 13);
    assert(invoke("SendMessageW", (uint32_t[]){child,0x8104,7,8}, 4) == 29);
    assert(!invoke("SetWindowLongW", (uint32_t[]){child,0,0x76543210}, 3));
    assert(invoke("GetWindowLongW", (uint32_t[]){child,0}, 2) == 0x76543210);
    assert(invoke("GetWindowLongW", (uint32_t[]){child,(uint32_t)-8}, 2) == parent);
    assert(!invoke("UnregisterClassW", (uint32_t[]){BASE+OTHER,BASE}, 2));
    assert(invoke("DestroyWindow", &parent, 1));
    assert(!invoke("IsWindow", &child, 1));
    assert(destroyed == 4 && destruction[0] == parent && destruction[1] == child &&
           destruction[2] == child && destruction[3] == parent);
    assert(!invoke("DestroyWindow", &child, 1)); /* Parent destruction closed the child. */
    assert(invoke("UnregisterClassW", (uint32_t[]){BASE+OTHER,BASE}, 2));
    assert(invoke("UnregisterClassW", (uint32_t[]){BASE+NAME,BASE}, 2));
    r86_window_bridge_close(&bridge);
    r86_process_close(&process);
    puts("PASS: two guest window classes, child lifetime and marshalled CREATESTRUCTW");
    return 0;
}
