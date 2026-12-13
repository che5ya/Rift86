#include "window_gdi.h"
#include "window_internal.h"
#include "win86_adapter.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <commctrl.h>
#endif

enum { BASE = 0x400000, FRAME = 0, CODE = 0x80, WC = 0x100, EX = 0x140,
       NAME = 0x220, OTHER = 0x250, TITLE = 0x280, GUEST_PROC = BASE + CODE };
static uint8_t ram[0x10000];
static R86PeImage image = {.base=BASE, .size=sizeof ram, .bytes=ram, .code_rva=CODE,
    .code_size=0x30, .image_size=0x1000, .process_size=sizeof ram};
static R86Process process = {.image=&image, .crt=BASE};
static R86PlatformBridge platform = {.image=&image, .process=&process};
static R86IconBridge icons = {.platform=&platform};
static R86WindowBridge bridge;
static R86GdiBridge gdi = {.window = &bridge};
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
    assert(args[0] && (address == GUEST_PROC || address == GUEST_PROC+4));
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
    } else if (args[1] == 0x100) {
        assert(address == GUEST_PROC+4 && args[2] == 0x25 && args[3] == 1);
        out.cpu.eax = 29;
    } else {
        assert(args[1] == 0x8104 && args[2] == 7 && args[3] == 8);
        out.cpu.eax = address == GUEST_PROC+4 ? 29 : 13;
    }
    return out;
}

static uint32_t draw(const char *dll, const char *name, const uint32_t *args, unsigned words);

static void install_classes(void)
{
    text_at(NAME, "Rift86TestParent"); text_at(OTHER, "Rift86TestChild");
    text_at(TITLE, "test title");
    r86_put_u32(ram + WC, 8); /* CS_DBLCLKS */
    r86_put_u32(ram + WC+4, GUEST_PROC); r86_put_u32(ram + WC+16, BASE);
    r86_put_u32(ram + WC+36, BASE+NAME);
    r86_put_u32(ram + EX, 48); r86_put_u32(ram + EX+8, GUEST_PROC+4);
    r86_put_u32(ram + EX+16, 4); r86_put_u32(ram + EX+20, BASE);
    r86_put_u32(ram + EX+40, BASE+OTHER);
    r86_put_u32(ram + WC+24, 0x12345678); /* Foreign cursor handle. */
    assert(!invoke("RegisterClassW", (uint32_t[]){BASE+WC}, 1));
    r86_put_u32(ram + WC+24, 0);
    uint32_t font = draw("GDI32.dll", "GetStockObject", (uint32_t[]){13}, 1);
    uint32_t brush = draw("GDI32.dll", "GetStockObject", (uint32_t[]){4}, 1);
    assert(font && brush);
    r86_put_u32(ram + WC+28, font);
    assert(!invoke("RegisterClassW", (uint32_t[]){BASE+WC}, 1));
    r86_put_u32(ram + WC+28, brush);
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

static uint32_t draw(const char *dll, const char *name, const uint32_t *args, unsigned words)
{
    for (unsigned i = 0; i < words; ++i) r86_put_u32(ram + 4 * i, args[i]);
    R86ProcessImport symbol = {dll, name};
    uint32_t count = 12, value = 42;
    assert(r86_gdi_dispatch(&gdi, &symbol, BASE, &count, &value) == 1);
    assert(count == words);
    return value;
}

static uint32_t create_control(const char *name, unsigned id)
{
    text_at(0x360, name);
    return invoke("CreateWindowExW", (uint32_t[]){
        0, BASE+0x360, 0, 0x40000000, 0, 0, 100, 24, parent, id, BASE, 0
    }, 12);
}

static uint32_t send_control(uint32_t hwnd, uint32_t msg, uint32_t wp, uint32_t lp)
{
    return invoke("SendMessageW", (uint32_t[]){hwnd,msg,wp,lp}, 4);
}

static void test_status_bar(void)
{
    text_at(0x320, "Ready");
    uint32_t status = invoke("CreateStatusWindowW", (uint32_t[]){0x40000000,BASE+0x320,parent,84}, 4);
    assert(status && status != parent);
    assert(invoke("GetParent", &status, 1) == parent);
    assert(invoke("GetDlgCtrlID", &status, 1) == 84);
    assert(!invoke("CreateStatusWindowW", (uint32_t[]){0x40000000,0,0,84}, 4));
    r86_put_u32(ram + 0x580, 45);
    r86_put_u32(ram + 0x584, UINT32_MAX);
    assert(send_control(status, 0x404, 2, BASE+0x580));
    assert(send_control(status, 0x40b, 1, BASE+0x320));
    uint32_t words = 4, bad = 0;
    const uint32_t msg[] = {status,0x404,2,BASE+sizeof ram-4};
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(ram+4*i, msg[i]);
    assert(r86_window_named_dispatch(&bridge, "SendMessageW", BASE, &words, &bad) == -1);
    assert(bad == msg[3] && words == 4);
    assert(invoke("DestroyWindow", &status, 1));
    assert(!invoke("IsWindow", &status, 1));
}

static void test_toolbar(void)
{
    uint32_t toolbar = create_control("ToolbarWindow32", 85);
    uint32_t rebar = create_control("ReBarWindow32", 86);
    assert(toolbar && rebar);
    send_control(toolbar, 0x41e, 20, 0);
    uint32_t list = draw("COMCTL32.dll", "ImageList_Create", (uint32_t[]){16,16,0x21,0,0}, 5);
    assert(list && !send_control(toolbar, 0x430, 0, list));
    assert(send_control(toolbar, 0x431, 0, 0) == list);
    assert(!draw("COMCTL32.dll", "ImageList_Destroy", &list, 1));

    const unsigned button = 0x580;
    const uint32_t record[] = {UINT32_MAX,40004,4,0,UINT32_MAX};
    for (unsigned i = 0; i < 5; ++i) r86_put_u32(ram + button + i * 4, record[i]);
    assert(send_control(toolbar, 0x444, 1, BASE+button));
    assert(send_control(toolbar, 0x418, 0, 0) == 1);
    assert(send_control(toolbar, 0x417, 0, BASE+0x5c0));
    assert(pe_u32(ram+0x5c4) == 40004);
    assert(send_control(toolbar, 0x41d, 0, BASE+0x5e0));

    r86_put_u32(ram+0x5e0, 12);
    r86_put_u32(ram+0x5e4, 0);
    r86_put_u32(ram+0x5e8, 0);
    assert(send_control(rebar, 0x404, 0, BASE+0x5e0));
    const uint32_t band[14] = {56,0x31,2,0,0,0,0,UINT32_MAX,toolbar,20,24,0};
    for (unsigned i = 0; i < 14; ++i) r86_put_u32(ram + 0x600 + i*4, band[i]);
    assert(send_control(rebar, 0x40a, UINT32_MAX, BASE+0x600));

    assert(send_control(toolbar, 0x430, 0, 0) == list);
    assert(draw("COMCTL32.dll", "ImageList_Destroy", &list, 1));
    assert(invoke("DestroyWindow", &toolbar, 1));
    assert(invoke("DestroyWindow", &rebar, 1));
}

static void test_dialog_item(void)
{
    uint32_t item = create_control("Static", 87);
    assert(item && invoke("GetDlgItem", (uint32_t[]){parent,87}, 2) == item);
    assert(invoke("SetDlgItemInt", (uint32_t[]){parent,87,(uint32_t)-42,1}, 4));
    assert(invoke("GetDlgItemTextW", (uint32_t[]){parent,87,BASE+0x520,4}, 4) == 3);
    assert(pe_u16(ram+0x520) == '-' && pe_u16(ram+0x524) == '2' && !pe_u16(ram+0x526));
    assert(!invoke("GetDlgItem", (uint32_t[]){parent,UINT32_MAX}, 2));
    assert(invoke("DestroyWindow", &item, 1));
}

static void test_default_messages(void)
{
    text_at(0x320, "Guest caption");
    assert(invoke("DefWindowProcW", (uint32_t[]){child,0x0c,0,BASE+0x320}, 4));
    assert(invoke("DefWindowProcW", (uint32_t[]){child,0x0e,0,0}, 4) == 13);
    assert(invoke("DefWindowProcW", (uint32_t[]){child,0x0d,6,BASE+0x520}, 4) == 5);
    assert(pe_u16(ram + 0x520) == 'G' && !pe_u16(ram + 0x52a));
    const uint32_t bad_text[] = {child,0x0d,32,BASE+sizeof ram-4};
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(ram + 4*i, bad_text[i]);
    uint32_t words = 4, value = 0;
    assert(r86_window_named_dispatch(&bridge, "DefWindowProcW", BASE, &words, &value) == -1);
    assert(value == bad_text[3] && words == 4);
}

static void test_owned_timers(void)
{
    assert(!invoke("KillTimer", (uint32_t[]){parent, 54}, 2));
    assert(invoke("SetTimer", (uint32_t[]){parent, 54, 5000, 0}, 4));
    assert(!invoke("KillTimer", (uint32_t[]){child, 54}, 2));
    assert(invoke("SetTimer", (uint32_t[]){parent, 54, 10000, 0}, 4));
    assert(!invoke("SetTimer", (uint32_t[]){parent, 55, 5000, GUEST_PROC}, 4));
    assert(invoke("KillTimer", (uint32_t[]){parent, 54}, 2));
    assert(!invoke("KillTimer", (uint32_t[]){parent, 54}, 2));
}

static void test_window_paint_dc(void)
{
    const uint32_t paint = BASE + 0x620;
    memset(ram + paint - BASE, 0x5a, 68);
    const uint32_t bad[] = {child, BASE + sizeof ram - 63};
    for (unsigned i = 0; i < 2; ++i) r86_put_u32(ram + 4*i, bad[i]);
    uint32_t words = 2, value = 0;
    R86ProcessImport begin = {"USER32.dll", "BeginPaint"};
    assert(r86_gdi_dispatch(&gdi, &begin, BASE, &words, &value) == -1 && value == bad[1]);
    assert(invoke("InvalidateRect", (uint32_t[]){child, 0, 0}, 3));
    uint32_t dc = draw("USER32.dll", "BeginPaint", (uint32_t[]){child, paint}, 2);
    assert(dc && pe_u32(ram + paint - BASE) == dc);
    assert(pe_u32(ram + paint - BASE + 64) == 0x5a5a5a5a);
    assert(!draw("USER32.dll", "ReleaseDC", (uint32_t[]){child, dc}, 2));
    assert(!draw("USER32.dll", "EndPaint", (uint32_t[]){parent, paint}, 2));
    assert(draw("USER32.dll", "EndPaint", (uint32_t[]){child, paint}, 2));
    assert(!draw("USER32.dll", "EndPaint", (uint32_t[]){child, paint}, 2));
    assert(!draw("GDI32.dll", "GetDeviceCaps", (uint32_t[]){dc, 88}, 2));
    assert(draw("GDI32.dll", "GetNearestColor", (uint32_t[]){dc, 0x123456}, 2) == UINT32_MAX);
}

static void test_pen_drawing(uint32_t dc)
{
    const char *g = "GDI32.dll";
    uint32_t pen = draw(g, "CreatePen", (uint32_t[]){0, 1, 0x1122cc}, 3);
    uint32_t prior = draw(g, "SelectObject", (uint32_t[]){dc, pen}, 2);
    assert(pen && prior && pen != prior);
    const uint32_t point = BASE + 0x720;
    assert(draw(g, "MoveToEx", (uint32_t[]){dc, 0, 2, 0}, 4));
    assert(draw(g, "LineTo", (uint32_t[]){dc, 3, 2}, 3));
    assert(draw(g, "MoveToEx", (uint32_t[]){dc, 1, 1, point}, 4));
    assert(pe_u32(ram + point - BASE) == 3 && pe_u32(ram + point - BASE + 4) == 2);
#ifdef _WIN32
    assert(draw(g, "GetPixel", (uint32_t[]){dc, 1, 2}, 3) == 0x1122cc);
#endif
    assert(draw(g, "Rectangle", (uint32_t[]){dc, 0, 0, 4, 4}, 5));
    const uint32_t bounds = BASE + 0x720;
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(ram + bounds - BASE + 4*i, i < 2 ? 0 : 4);
    uint32_t brush = draw(g, "CreateSolidBrush", (uint32_t[]){0x2288aa}, 1);
    assert(brush && draw("USER32.dll", "FrameRect", (uint32_t[]){dc, bounds, brush}, 3));
    assert(!draw("USER32.dll", "FrameRect", (uint32_t[]){dc, bounds, pen}, 3));
    assert(draw(g, "DeleteObject", &brush, 1));
    assert(draw(g, "SelectObject", (uint32_t[]){dc, prior}, 2) == pen);
    assert(draw(g, "DeleteObject", &pen, 1));
}

static void test_bitmap_transfer(void)
{
    const char *g = "GDI32.dll";
    uint32_t screen = draw("USER32.dll", "GetDC", &child, 1);
    uint32_t dc[2], bitmap[2], old[2];
    for (unsigned i = 0; i < 2; ++i) {
        dc[i] = draw(g, "CreateCompatibleDC", &screen, 1);
        bitmap[i] = draw(g, "CreateCompatibleBitmap", (uint32_t[]){screen, 4, 4}, 3);
        old[i] = draw(g, "SelectObject", (uint32_t[]){dc[i], bitmap[i]}, 2);
    }
    uint32_t brush = draw(g, "CreateSolidBrush", (uint32_t[]){0x332211}, 1);
    const uint32_t rect = BASE + 0x700;
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(ram + rect - BASE + 4*i, i >= 2 ? 4 : 0);
    uint32_t blit[] = {dc[1], 0, 0, 4, 4, dc[0], 0, 0, 0xcc0020};
    blit[5] = brush;
    assert(!draw(g, "BitBlt", blit, 9));
    blit[5] = dc[0];
    assert(draw(g, "BitBlt", blit, 9));
#ifdef _WIN32
    assert(draw("USER32.dll", "FillRect", (uint32_t[]){dc[0], rect, brush}, 3));
    assert(draw(g, "BitBlt", blit, 9));
    assert(draw(g, "GetPixel", (uint32_t[]){dc[1], 1, 1}, 3) == 0x332211);
#endif
    test_pen_drawing(dc[1]);
    assert(draw(g, "DeleteObject", &brush, 1));
    for (unsigned i = 0; i < 2; ++i) {
#ifdef _WIN32
        assert(draw(g, "SelectObject", (uint32_t[]){dc[i], old[i]}, 2));
#else
        (void)old;
#endif
        assert(draw(g, "DeleteDC", &dc[i], 1));
        assert(draw(g, "DeleteObject", &bitmap[i], 1));
    }
    assert(draw("USER32.dll", "ReleaseDC", (uint32_t[]){child, screen}, 2));
}

static void test_edit_control(void)
{
    const uint32_t edit = create_control("Edit", 88);
    assert(edit);
    uint32_t font = draw("GDI32.dll", "GetStockObject", (uint32_t[]){17}, 1);
    uint32_t brush = draw("GDI32.dll", "GetStockObject", (uint32_t[]){4}, 1);
    assert(font && brush);
    send_control(edit, 0x30, font, 0);
    assert(send_control(edit, 0x31, 0, 0) == font);
    send_control(edit, 0x30, brush, 0);
    assert(send_control(edit, 0x31, 0, 0) == font);
    text_at(0x320, "Page 123");
    assert(send_control(edit, 0x0c, 0, BASE+0x320));
    assert(send_control(edit, 0x0e, 0, 0) == 8);
    assert(send_control(edit, 0x0d, 5, BASE+0x500) == 4);
    assert(pe_u16(ram + 0x500) == 'P' && pe_u16(ram + 0x508) == 0);

    send_control(edit, 0xb1, 5, 8);
    assert(send_control(edit, 0xb0, BASE+0x520, BASE+0x524) == 0x00080005);
    assert(pe_u32(ram + 0x520) == 5 && pe_u32(ram + 0x524) == 8);
    send_control(edit, 0xb2, 0, BASE+0x550);
    assert(pe_u32(ram + 0x558) > pe_u32(ram + 0x550));

    uint32_t old_proc = invoke("GetWindowLongW", (uint32_t[]){edit, (uint32_t)-4}, 2);
    assert(old_proc && old_proc != GUEST_PROC+4);
    assert(invoke("SetWindowLongW", (uint32_t[]){edit, (uint32_t)-4, GUEST_PROC+4}, 3) == old_proc);
    assert(invoke("GetWindowLongW", (uint32_t[]){edit, (uint32_t)-4}, 2) == GUEST_PROC+4);
    assert(send_control(edit, 0x100, 0x25, 1) == 29);
    assert(invoke("CallWindowProcW", (uint32_t[]){old_proc, edit, 0x0e, 0, 0}, 5) == 8);
    const uint32_t bad_proc[] = {edit, (uint32_t)-4, BASE+TITLE};
    for (unsigned i = 0; i < 3; ++i) r86_put_u32(ram + 4*i, bad_proc[i]);
    uint32_t words = 3, bad = 0;
    assert(r86_window_named_dispatch(&bridge, "SetWindowLongW", BASE, &words, &bad) == -1);
    assert(bad == BASE+TITLE);
    assert(invoke("SetWindowLongW", (uint32_t[]){edit, (uint32_t)-4, old_proc}, 3) == GUEST_PROC+4);
    assert(invoke("GetWindowLongW", (uint32_t[]){edit, (uint32_t)-4}, 2) == old_proc);
    assert(invoke("DestroyWindow", &edit, 1));
}

static uint32_t stock_asset(const char *name, uint32_t resource)
{
    r86_put_u32(ram, 0);
    r86_put_u32(ram + 4, resource);
    uint32_t words = 2, value = 0;
    assert(r86_icons_dispatch(&icons, name, BASE, &words, &value) == 1 && words == 2);
    return value;
}

static void test_class_cursor(void)
{
    const uint32_t cursor_field = (uint32_t)-12;
    const uint32_t one = create_control("Edit", 91), two = create_control("Edit", 92);
    assert(one && two);
    uint32_t arrow = stock_asset("LoadCursorW", 32512), icon = stock_asset("LoadIconW", 32512);
    assert(arrow && icon);
    uint32_t previous = invoke("GetClassLongW", (uint32_t[]){one,cursor_field}, 2);
    assert(invoke("SetClassLongW", (uint32_t[]){one,cursor_field,arrow}, 3) == previous);
    assert(invoke("GetClassLongW", (uint32_t[]){two,cursor_field}, 2) == arrow);
    assert(!invoke("SetClassLongW", (uint32_t[]){two,cursor_field,icon}, 3));
    assert(invoke("GetClassLongW", (uint32_t[]){one,cursor_field}, 2) == arrow);
    const uint32_t created_later = create_control("Edit", 93);
    assert(created_later && invoke("GetClassLongW", (uint32_t[]){created_later,cursor_field}, 2) == arrow);
#ifdef _WIN32
    R86Window *edit = r86_window_lookup(&bridge, created_later);
    HWND hwnd = edit->host.window;
    HCURSOR before = GetCursor();
    uintptr_t native = 0;
    assert(r86_icons_host(&icons, arrow, 1, &native) && native);
    assert(SendMessageW(hwnd, WM_SETCURSOR, (WPARAM)hwnd, HTCLIENT));
    assert(GetCursor() == (HCURSOR)native);
    SetCursor(before);
#else
    assert(!invoke("GetFocus", NULL, 0));
    assert(!invoke("SetFocus", &two, 1));
    assert(invoke("GetFocus", NULL, 0) == two);
    assert(!invoke("SetFocus", (uint32_t[]){UINT32_MAX}, 1));
    assert(invoke("GetFocus", NULL, 0) == two);
    assert(invoke("SetFocus", (uint32_t[]){0}, 1) == two);
#endif
    assert(invoke("SetClassLongW", (uint32_t[]){one,cursor_field,previous}, 3) == arrow);
    assert(invoke("DestroyWindow", &created_later, 1));
    assert(invoke("DestroyWindow", &two, 1) && invoke("DestroyWindow", &one, 1));
}

static void test_cursor_info(void)
{
    const char *user = "USER32.dll", *gdi32 = "GDI32.dll";
    uint32_t arrow = stock_asset("LoadCursorW", 32512);
    const uint32_t info = BASE + 0x700, bitmap = BASE + 0x720;
    const uint32_t get[] = {arrow, info};
    assert(arrow && draw(user, "GetIconInfo", get, 2));
    assert(!pe_u32(ram + 0x700)); /* ICONINFO.fIcon is false for the cursor. */
    uint32_t mask = pe_u32(ram + 0x70c), color = pe_u32(ram + 0x710);
    assert(mask && draw(gdi32, "GetObjectW", (uint32_t[]){mask,24,bitmap}, 3) == 24);
    assert(pe_u32(ram + 0x724) && pe_u32(ram + 0x728));
    r86_put_u32(ram + 0x704, 1); /* Move the hotspot, as the editor does. */
    uint32_t created = draw(user, "CreateIconIndirect", &info, 1);
    assert(created && created != arrow);
    assert(draw(gdi32, "DeleteObject", &mask, 1));
    if (color) assert(draw(gdi32, "DeleteObject", &color, 1));
    assert(!draw(gdi32, "DeleteObject", &mask, 1));
    uintptr_t native;
    assert(r86_icons_host(&icons, created, 1, &native) && !r86_icons_host(&icons, created, 0, &native));
    uint32_t words = 1, value = 0;
    r86_put_u32(ram, created);
    assert(r86_icons_dispatch(&icons, "DestroyCursor", BASE, &words, &value) == 1 && words == 1 && value);
    assert(!r86_icons_host(&icons, created, 1, &native));
    assert(!draw(user, "GetIconInfo", (uint32_t[]){created,info}, 2));
    r86_put_u32(ram, arrow);
    r86_put_u32(ram + 4, BASE + (uint32_t)sizeof ram - 16);
    words = 2;
    assert(r86_gdi_dispatch(&gdi, &(R86ProcessImport){user,"GetIconInfo"}, BASE, &words, &value) == -1 &&
           value == BASE + sizeof ram - 16);
}

static void test_tabs(void)
{
    uint32_t tab = create_control("SysTabControl32", 94);
    assert(tab);
    text_at(0x320, "Document");
    const unsigned fields = 0x680, buffer = 0x6a0;
    memset(ram + fields, 0, 28);
    r86_put_u32(ram + fields, 9); /* TCIF_TEXT | TCIF_PARAM */
    r86_put_u32(ram + fields + 12, BASE+0x320);
    r86_put_u32(ram + fields + 24, 0x12345678);
    assert(send_control(tab, 0x133e, 0, BASE+fields) == 0);
    assert(send_control(tab, 0x133e, 1, BASE+fields) == 1);
    assert(invoke("SetParent", (uint32_t[]){tab, child}, 2) == parent);
    assert(invoke("GetParent", &tab, 1) == child);
    assert(invoke("GetDlgItem", (uint32_t[]){child, 94}, 2) == tab);
    assert(!invoke("GetDlgItem", (uint32_t[]){parent, 94}, 2));
    assert(invoke("IsChild", (uint32_t[]){parent, tab}, 2));
#ifdef _WIN32
    assert(GetParent(r86_window_lookup(&bridge, tab)->host.window) ==
           r86_window_lookup(&bridge, child)->host.window);
#endif
    assert(!invoke("SetParent", (uint32_t[]){child, tab}, 2) && platform.last_error == 87);
    assert(!invoke("SetParent", (uint32_t[]){tab, 0x12345678}, 2) && platform.last_error == 1400);
    assert(invoke("GetParent", &tab, 1) == child);
    assert(invoke("SetParent", (uint32_t[]){tab, 0}, 2) == child);
    assert(!invoke("GetParent", &tab, 1));
    assert(!invoke("SetParent", (uint32_t[]){tab, parent}, 2)); /* Previous parent was the desktop. */
    assert(invoke("GetParent", &tab, 1) == parent);
    uint32_t foreground = invoke("GetForegroundWindow", NULL, 0);
    assert(!foreground || r86_window_lookup(&bridge, foreground));
    assert(send_control(tab, 0x1304, 0, 0) == 2);
    send_control(tab, 0x130c, 1, 0);
    assert(send_control(tab, 0x130b, 0, 0) == 1);
    text_at(0x320, "Renamed");
    assert(send_control(tab, 0x133d, 1, BASE+fields));
    r86_put_u32(ram + fields + 12, BASE+buffer);
    r86_put_u32(ram + fields + 16, 16);
    r86_put_u32(ram + fields + 24, 0);
    assert(send_control(tab, 0x133c, 1, BASE+fields));
    assert(pe_u16(ram + buffer) == 'R' && pe_u32(ram + fields + 24) == 0x12345678);
    assert(!send_control(tab, 0x1308, 3, 0));
    assert(send_control(tab, 0x1308, 0, 0) && send_control(tab, 0x1304, 0, 0) == 1);
    assert(send_control(tab, 0x1309, 0, 0) && send_control(tab, 0x1304, 0, 0) == 0);
    assert(invoke("DestroyWindow", &tab, 1));
}

static void test_font(void)
{
    const char *dll = "gdi32.dll";
    const uint32_t font_info = BASE + 0x400, metric = BASE + 0x480;
    uint32_t dc = draw(dll, "CreateCompatibleDC", (uint32_t[]){0}, 1);
    assert(dc);
    uint32_t screen = draw("USER32.dll", "GetDC", &child, 1);
    assert(screen);
    assert(!draw("USER32.dll", "ReleaseDC", (uint32_t[]){parent,screen}, 2));
    assert(draw("USER32.dll", "ReleaseDC", (uint32_t[]){child,screen}, 2));
    r86_put_u32(ram + 0x400, 18);
    uint32_t font = draw(dll, "CreateFontIndirectW", &font_info, 1);
    assert(font && font != dc);
    uint32_t window_dc = draw("USER32.dll", "GetWindowDC", &child, 1);
    assert(window_dc);
    uint32_t window_font = draw(dll, "SelectObject", (uint32_t[]){window_dc,font}, 2);
    assert(window_font);
    text_at(0x320, "Page:");
    assert(draw(dll, "GetTextExtentPoint32W", (uint32_t[]){window_dc,BASE+0x320,5,metric}, 4));
    assert(pe_u32(ram + 0x480) > 0 && pe_u32(ram + 0x484) > 0);
    assert(draw(dll, "SelectObject", (uint32_t[]){window_dc,window_font}, 2) == font);
    assert(!draw("USER32.dll", "ReleaseDC", (uint32_t[]){parent,window_dc}, 2));
    assert(draw("USER32.dll", "ReleaseDC", (uint32_t[]){child,window_dc}, 2));
    assert(!draw("USER32.dll", "ReleaseDC", (uint32_t[]){child,window_dc}, 2));
    uint32_t previous = draw(dll, "SelectObject", (uint32_t[]){dc,font}, 2);
    assert(previous);
    assert(draw(dll, "GetTextMetricsW", (uint32_t[]){dc,metric}, 2));
    assert(pe_u32(ram + 0x480) > 0);
    assert(!draw(dll, "GetTextMetricsW", (uint32_t[]){font,metric}, 2));
    assert(draw(dll, "SelectObject", (uint32_t[]){dc,previous}, 2) == font);
    assert(draw(dll, "DeleteObject", &font, 1));
    assert(draw(dll, "DeleteDC", &dc, 1) && !draw(dll, "DeleteDC", &dc, 1));
}

static void test_formatted_text(void)
{
    uint32_t dc = draw("GDI32.dll", "CreateCompatibleDC", (uint32_t[]){0}, 1);
    const uint32_t text = BASE + 0x741, rect = BASE + 0x780;
    text_at(text - BASE, "Test");
    uint32_t args[] = {dc, text, UINT32_MAX, rect, 0x0c20}; /* CALCRECT | NOPREFIX | SINGLELINE */
    memset(ram + rect - BASE, 0, 20);
    r86_put_u32(ram + rect - BASE + 16, 0x12345678);
    assert(draw("USER32.dll", "DrawTextW", args, 5));
    uint32_t full_width = pe_u32(ram + rect - BASE + 8);
    assert(full_width && pe_u32(ram + rect - BASE + 12));
    args[2] = 2;
    assert(draw("USER32.dll", "DrawTextW", args, 5));
    assert(pe_u32(ram + rect - BASE + 8) < full_width);
    assert(pe_u32(ram + rect - BASE + 16) == 0x12345678);
    args[3] = BASE + sizeof ram - 15;
    for (unsigned i = 0; i < 5; ++i) r86_put_u32(ram + 4*i, args[i]);
    R86ProcessImport symbol = {"USER32.dll", "DrawTextW"};
    uint32_t count = 5, value = 0;
    assert(r86_gdi_dispatch(&gdi, &symbol, BASE, &count, &value) == -1 && value == args[3]);
    assert(draw("GDI32.dll", "DeleteDC", &dc, 1));
}

static void test_bitmap(void)
{
    const unsigned root = 0x800, dib = root + 88, object = 0x500;
    /* Numeric RT_BITMAP/100/neutral with a 2 x 1, 32-bpp DIB. */
    const uint32_t tree[] = {0,0,0,0x10000,2,0x80000018,
                             0,0,0,0x10000,100,0x80000030,
                             0,0,0,0x10000,0,72,
                             dib,48,0,0};
    for (unsigned i = 0; i < sizeof tree / sizeof tree[0]; ++i)
        r86_put_u32(ram + root + 4 * i, tree[i]);
    r86_put_u32(ram + dib, 40);
    r86_put_u32(ram + dib + 4, 2);
    r86_put_u32(ram + dib + 8, 1);
    r86_put_u32(ram + dib + 12, 0x200001);
    r86_put_u32(ram + dib + 40, 0xff0000ff);
    r86_put_u32(ram + dib + 44, 0xff00ff00);
    image.resource_rva = root;
    image.resource_size = 136;
    uint32_t load[] = {BASE,100,0,0,0,0x2000};
    uint32_t bitmap = draw("USER32.dll", "LoadImageW", load, 6);
    assert(bitmap);
    uint32_t info[] = {bitmap,24,BASE+object};
    assert(draw("GDI32.dll", "GetObjectW", info, 3) == 24);
    uint32_t guest_pixels = pe_u32(ram + object + 20);
    uint8_t *pixels = r86_process_span(&process, guest_pixels, 8, 1);
    assert(pixels && pe_u32(pixels) == 0xff0000ff && pe_u32(ram+object+4) == 2);
    r86_put_u32(pixels, 0xff112233);
    uint32_t copy = draw("USER32.dll", "CopyImage", (uint32_t[]){bitmap,0,0,0,0x2000}, 5);
    assert(copy && copy != bitmap);
    info[0] = copy;
    assert(draw("GDI32.dll", "GetObjectW", info, 3) == 24);
    uint32_t copy_va = pe_u32(ram + object + 20);
    assert(copy_va != guest_pixels && pe_u32(r86_process_span(&process, copy_va, 8, 0)) == 0xff112233);
    uint32_t list = draw("COMCTL32.dll", "ImageList_Create", (uint32_t[]){1,1,0x21,0,0}, 5);
    assert(list && draw("COMCTL32.dll", "ImageList_AddMasked", (uint32_t[]){list,copy,0}, 3) == 0);
    assert(draw("COMCTL32.dll", "ImageList_Destroy", &list, 1));
    assert(!draw("COMCTL32.dll", "ImageList_Destroy", &list, 1));
    assert(draw("GDI32.dll", "DeleteObject", &copy, 1));
    assert(draw("GDI32.dll", "DeleteObject", &bitmap, 1));
    load[5] = 0; /* LoadImageW defaults to a device-dependent toolbar bitmap. */
    uint32_t toolbar_bitmap = draw("USER32.dll", "LoadImageW", load, 6);
    assert(toolbar_bitmap);
    uint32_t scaled = draw("USER32.dll", "CopyImage", (uint32_t[]){toolbar_bitmap,0,4,2,8}, 5);
    assert(scaled && scaled != toolbar_bitmap);
    info[0] = scaled;
    assert(draw("GDI32.dll", "GetObjectW", info, 3) == 24);
    assert(pe_u32(ram + object + 4) == 4 && pe_u32(ram + object + 8) == 2);
    assert(!draw("GDI32.dll", "DeleteObject", &toolbar_bitmap, 1));
    assert(draw("GDI32.dll", "DeleteObject", &scaled, 1));
    r86_put_u32(ram + dib + 8, 100); /* Pixel rows extend past the resource. */
    assert(!draw("USER32.dll", "LoadImageW", load, 6));
    load[5] = 0x2000;
    assert(!draw("USER32.dll", "LoadImageW", load, 6));
}

int main(void)
{
    r86_window_bridge_init(&bridge, &image);
    bridge.process = &process;
    bridge.gdi = &gdi;
    bridge.icons = &icons;
    bridge.last_error = &platform.last_error;
#ifdef _WIN32
    INITCOMMONCONTROLSEX groups = {sizeof groups, ICC_WIN95_CLASSES | ICC_COOL_CLASSES | ICC_BAR_CLASSES};
    assert(InitCommonControlsEx(&groups));
#endif
    install_classes();
    test_font();
    test_formatted_text();
    test_status_bar();
    test_toolbar();
    test_dialog_item();
    test_edit_control();
    test_class_cursor();
    test_cursor_info();
    test_default_messages();
    test_owned_timers();
    test_window_paint_dc();
    test_bitmap_transfer();
    test_tabs();
    test_bitmap();
    r86_gdi_close(&gdi);
    assert(invoke("GetDlgCtrlID", &child, 1) == 123);
    assert(invoke("IsWindowUnicode", &child, 1));
    r86_put_u32(ram+0x300, 44);
    assert(invoke("GetWindowPlacement", (uint32_t[]){parent,BASE+0x300}, 2));
    assert(pe_u32(ram+0x300) == 44);
    assert(invoke("ScrollWindow", (uint32_t[]){child,0,1,0,0}, 5));
    assert(invoke("GetClientRect", (uint32_t[]){child,BASE+0x300}, 2));
    assert(pe_u32(ram+0x300) == 0 && pe_u32(ram+0x304) == 0);
    assert(pe_u32(ram+0x308) == 100 && pe_u32(ram+0x30c) == 100);
    assert(invoke("GetWindowRect", (uint32_t[]){child,BASE+0x300}, 2));
    r86_put_u32(ram+0x300, pe_u32(ram+0x300) - 3);
    r86_put_u32(ram+0x304, pe_u32(ram+0x304) + 5);
    assert(invoke("ScreenToClient", (uint32_t[]){child,BASE+0x300}, 2));
    assert((int32_t)pe_u32(ram+0x300) == -3 && pe_u32(ram+0x304) == 5);
    assert(!invoke("GetClientRect", (uint32_t[]){0,BASE+0x300}, 2));
    r86_put_u32(ram, child);
    r86_put_u32(ram+4, BASE+sizeof ram-15);
    uint32_t words = 2, bad = 0;
    assert(r86_window_named_dispatch(&bridge,"GetClientRect",BASE,&words,&bad) == -1);
    assert(bad == BASE+sizeof ram-15);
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
    r86_icons_close(&icons);
    r86_process_close(&process);
    puts("PASS: guest windows, common controls, font and DC ownership, and embedded DIB pixel copies");
    return 0;
}
