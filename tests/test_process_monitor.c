#include "process_monitor.h"
#include "pe_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { BASE = 0x400000, BUFFER_RVA = 33 };
static uint8_t ram[256];
static R86PeImage image = {.bytes = ram, .size = sizeof ram, .base = BASE, .code_rva = 200, .code_size = 24};
static R86Process process = {.image = &image};
static R86PlatformBridge platform = {.process = &process};
static R86MonitorBridge bridge = {.platform = &platform};

static uint32_t call(const char *name, unsigned n, int status)
{
    uint32_t argc = 8, val = 0;
    assert(r86_monitor_supported(name));
    assert(r86_monitor_dispatch(&bridge, name, BASE, &argc, &val) == status);
    assert(argc == n);
    return val;
}

static void arg(unsigned i, uint32_t value) { r86_put_u32(ram + 4 * i, value); }

static uint32_t check_selection(void)
{
    arg(0, 0); arg(1, 0); arg(2, 0);
    uint32_t primary = call("MonitorFromPoint", 3, 1);
    assert(primary);
    arg(0, INT32_MAX); arg(1, INT32_MAX);
    assert(!call("MonitorFromPoint", 3, 1));
    arg(2, 1);
    assert(call("MonitorFromPoint", 3, 1) == primary);
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(ram + BUFFER_RVA + 4*i, i < 2 ? 0 : 2);
    arg(0, BASE + BUFFER_RVA); arg(1, 2);
    assert(call("MonitorFromRect", 2, 1) == primary);
    arg(0, BASE + sizeof ram - 12);
    assert(call("MonitorFromRect", 2, -1) == BASE + sizeof ram - 12);
    return primary;
}

static void check_info(uint32_t monitor)
{
    arg(0, monitor); arg(1, BASE + BUFFER_RVA);
    for (unsigned size = 40; size <= 104; size += 64) {
        memset(ram + BUFFER_RVA - 1, 0xcc, size + 2);
        r86_put_u32(ram + BUFFER_RVA, size);
        assert(call("GetMonitorInfoW", 2, 1));
        assert(ram[BUFFER_RVA-1] == 0xcc && ram[BUFFER_RVA+size] == 0xcc);
#ifdef _WIN32
        HMONITOR primary = MonitorFromPoint((POINT){0,0}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFOEXW native = {0}; native.cbSize = size;
        assert(GetMonitorInfoW(primary, (MONITORINFO *)&native));
        assert(!memcmp(ram + BUFFER_RVA, &native, size));
#else
        assert(pe_u32(ram + BUFFER_RVA + 12) == 1366 && pe_u32(ram + BUFFER_RVA + 16) == 768);
        assert(pe_u32(ram + BUFFER_RVA + 32) == 728 && pe_u32(ram + BUFFER_RVA + 36) == 1);
        if (size == 104) assert(pe_u16(ram + BUFFER_RVA + 40) == '\\');
#endif
    }
    uint8_t before[104];
    memcpy(before, ram + BUFFER_RVA, sizeof before);
    arg(0, monitor + 20);
    assert(!call("GetMonitorInfoW", 2, 1) && platform.last_error == 1461);
    assert(!memcmp(before, ram + BUFFER_RVA, sizeof before));
    arg(0, monitor);
    r86_put_u32(ram + BUFFER_RVA, 41);
    assert(!call("GetMonitorInfoW", 2, 1) && platform.last_error == 87);
    arg(1, BASE + 176); r86_put_u32(ram + 176, 40); /* Output crosses executable bytes. */
    assert(call("GetMonitorInfoW", 2, -1) == BASE + 176);
}

static void check_values(void)
{
    arg(0, 0); uint32_t w = call("GetSystemMetrics", 1, 1);
    arg(0, 5); uint32_t c = call("GetSysColor", 1, 1);
    arg(0, BASE + BUFFER_RVA); uint32_t cursor_ok = call("GetCursorPos", 1, 1);
#ifdef _WIN32
    assert(w == (uint32_t)GetSystemMetrics(SM_CXSCREEN) && c == GetSysColor(COLOR_WINDOW));
    POINT native;
    assert(cursor_ok || !GetCursorPos(&native)); /* May be an inaccessible input desktop. */
#else
    assert(w == 1366 && c == 0xffffff);
    assert(cursor_ok && pe_u32(ram + BUFFER_RVA) == 683 && pe_u32(ram + BUFFER_RVA + 4) == 384);
#endif
    arg(0, BASE + 196);
    assert(call("GetCursorPos", 1, -1) == BASE + 196);
    uint32_t argc = 2, value = 0;
    assert(r86_monitor_dispatch(&bridge, "MonitorFromPoint", BASE, &argc, &value) == -1 && value == BASE);
    assert(!r86_monitor_supported("GetSysColorBrush"));
}

static void check_work_area(void)
{
    arg(0, 0x30); arg(1, 0); arg(2, BASE + BUFFER_RVA); arg(3, 0);
    memset(ram + BUFFER_RVA - 1, 0xcc, 18);
    assert(call("SystemParametersInfoW", 4, 1));
    assert(ram[BUFFER_RVA-1] == 0xcc && ram[BUFFER_RVA+16] == 0xcc);
#ifdef _WIN32
    RECT native;
    assert(SystemParametersInfoW(SPI_GETWORKAREA, 0, &native, 0));
    assert(!memcmp(ram + BUFFER_RVA, &native, 16));
#else
    assert(!pe_u32(ram + BUFFER_RVA) && !pe_u32(ram + BUFFER_RVA + 4));
    assert(pe_u32(ram + BUFFER_RVA + 8) == 1366 && pe_u32(ram + BUFFER_RVA + 12) == 728);
#endif
    arg(2, BASE + 188);
    assert(call("SystemParametersInfoW", 4, -1) == BASE + 188);
    arg(0, 0x2f); /* SPI_SETWORKAREA is not dispatched. */
    assert(!call("SystemParametersInfoW", 8, 0));
}

static void check_wheel_lines(void)
{
    arg(0, 0x68); arg(1, 0); arg(2, BASE + BUFFER_RVA); arg(3, 0);
    memset(ram + BUFFER_RVA - 1, 0xcc, 6);
    assert(call("SystemParametersInfoW", 4, 1));
    assert(ram[BUFFER_RVA-1] == 0xcc && ram[BUFFER_RVA+4] == 0xcc);
#ifdef _WIN32
    UINT expected = 0;
    assert(SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &expected, 0));
#else
    unsigned expected = 3;
#endif
    assert(pe_u32(ram + BUFFER_RVA) == expected);
    arg(2, BASE + 198); /* First two bytes writable, last two are executable. */
    memset(ram + 198, 0xcc, 4);
    assert(call("SystemParametersInfoW", 4, -1) == BASE + 198);
    assert(pe_u32(ram + 198) == UINT32_C(0xcccccccc));
    arg(0, 0x69); /* SPI_SETWHEELSCROLLLINES is not dispatched. */
    assert(!call("SystemParametersInfoW", 8, 0));
}

int main(void)
{
    uint32_t primary = check_selection();
    check_info(primary);
    check_values();
    check_work_area();
    check_wheel_lines();
    r86_monitor_close(&bridge);
    arg(0, primary); arg(1, BASE + BUFFER_RVA); r86_put_u32(ram + BUFFER_RVA, 40);
    assert(!call("GetMonitorInfoW", 2, 1) && platform.last_error == 1461);
    r86_monitor_close(&bridge);
    puts("PASS: desktop metrics, cursor, monitor selection, opaque handles and bounded MONITORINFOEXW");
    return 0;
}
