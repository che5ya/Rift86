/* Win86emu user32_stub provides the guest stdcall signatures. POINT is passed
 * by value to MonitorFromPoint. No guest value is a native monitor handle. */
#include "process_monitor.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
_Static_assert(sizeof(MONITORINFO) == 40 && sizeof(MONITORINFOEXW) == 104, "Win32 monitor layout");
_Static_assert(sizeof(NONCLIENTMETRICSW) == 504 && offsetof(NONCLIENTMETRICSW, lfMessageFont) == 408,
               "Win32 nonclient metrics layout");
#endif

typedef enum { COLOR, METRIC, CURSOR, SET_CURSOR, FROM_POINT, FROM_RECT, INFO, PARAMETER, UNKNOWN } Operation;
static const struct { const char *name; uint32_t words; } exports[] = {
    [COLOR] = {"GetSysColor",1}, [METRIC] = {"GetSystemMetrics",1}, [CURSOR] = {"GetCursorPos",1}, [SET_CURSOR] = {"SetCursorPos",2},
    [FROM_POINT] = {"MonitorFromPoint",3}, [FROM_RECT] = {"MonitorFromRect",2}, [INFO] = {"GetMonitorInfoW",2},
    [PARAMETER] = {"SystemParametersInfoW",4}
};
struct R86Monitor { uintptr_t native; uint32_t token; R86Monitor *next; };
typedef struct {
    R86MonitorBridge *bridge;
    const uint8_t *args;
    uint32_t *value;
} Call;

static Operation operation(const char *name)
{
    for (unsigned i = 0; i < UNKNOWN; ++i)
        if (!strcmp(name, exports[i].name)) return (Operation)i;
    return UNKNOWN;
}

int r86_monitor_supported(const char *name) { return operation(name) != UNKNOWN; }

static int fail(Call *c, uint32_t error)
{
    c->bridge->platform->last_error = error;
    *c->value = 0;
    return 1;
}

static uint8_t *span(Call *c, uint32_t va, size_t bytes, int writable)
{
    uint8_t *out = r86_process_span(c->bridge->platform->process, va, bytes, writable);
    if (!out) *c->value = va;
    return out;
}

static int issue(Call *c, uintptr_t native)
{
    if (!native) return 1;
    R86Monitor *head = c->bridge->monitors;
    for (R86Monitor *m = head; m; m = m->next) {
        if (m->native == native) { *c->value = m->token; return 1; }
    }
    uint32_t token = head ? head->token + 1 : UINT32_C(0x74200001);
    if (token > UINT32_C(0x742fffff)) return fail(c, 8);
    R86Monitor *m = malloc(sizeof *m);
    if (!m) return fail(c, 8);
    *m = (R86Monitor){native, token, head};
    c->bridge->monitors = m;
    *c->value = token;
    return 1;
}

#ifndef _WIN32
/* One headless 1366x768 desktop and a 40-pixel taskbar; coordinates are in
 * physical pixels. Windows always queries the actual monitors and palette. */
enum { WIDTH = 1366, HEIGHT = 768, WORK_HEIGHT = 728 };
static int metric(int32_t index, uint32_t *value)
{
    switch (index) {
    case 0: case 78: *value = WIDTH; break;       /* SM_CXSCREEN / CXVIRTUALSCREEN */
    case 1: case 79: *value = HEIGHT; break;      /* SM_CYSCREEN / CYVIRTUALSCREEN */
    case 2: case 3: case 9: case 10: *value = 17; break; /* scrollbars and thumbs */
    case 4: *value = 23; break;                  /* SM_CYCAPTION */
    case 11: case 12: case 13: case 14: *value = 32; break; /* icon and cursor */
    case 76: case 77: *value = 0; break;          /* virtual screen origin */
    case 80: *value = 1; break;                  /* SM_CMONITORS */
    default: return 0;
    }
    return 1;
}

static uint32_t color(uint32_t index)
{
    /* Deterministic COLORREFs in standard Win32 COLOR_* index order. */
    static const uint32_t values[] = {
        0xc8c8c8,0x000000,0x995400,0xbfa69a,0xf0f0f0,0xffffff,0x646464,0x000000,
        0x000000,0xffffff,0xb4b4b4,0xfcf7f4,0xababab,0xd77800,0xffffff,0xf0f0f0,
        0xa0a0a0,0x6d6d6d,0x000000,0x000000,0xffffff,0x696969,0xe3e3e3,0x000000,
        0xe1ffff,0x000000,0xcc6600,0xdfa67b,0xf2e4d7,0xd77800,0xf0f0f0
    };
    return index < sizeof values / sizeof values[0] ? values[index] : 0;
}
#endif

static int selection(Call *c, Operation op)
{
    uint32_t flags = pe_u32(c->args + (op == FROM_POINT ? 8 : 4));
    if (flags > 2) return fail(c, 1004); /* ERROR_INVALID_FLAGS */
    int32_t x, y, right = 0, bottom = 0;
    const uint8_t *p = c->args;
    if (op == FROM_RECT) {
        p = span(c, pe_u32(c->args), 16, 0);
        if (!p) return -1;
        right = (int32_t)pe_u32(p + 8);
        bottom = (int32_t)pe_u32(p + 12);
    }
    x = (int32_t)pe_u32(p);
    y = (int32_t)pe_u32(p + 4);
#ifdef _WIN32
    HMONITOR m;
    if (op == FROM_POINT) m = MonitorFromPoint((POINT){x,y}, flags);
    else {
        RECT r = {x,y,right,bottom};
        m = MonitorFromRect(&r, flags);
    }
    return issue(c, (uintptr_t)m);
#else
    int inside = op == FROM_POINT ? x >= 0 && x < WIDTH && y >= 0 && y < HEIGHT
                                  : x < WIDTH && y < HEIGHT && right > 0 && bottom > 0 && x < right && y < bottom;
    return issue(c, (inside || flags) ? 1 : 0);
#endif
}

static int info(Call *c)
{
    uint32_t token = pe_u32(c->args), va = pe_u32(c->args + 4);
    const uint8_t *cb = span(c, va, 4, 0);
    if (!cb) return -1;
    uint32_t size = pe_u32(cb);
    if (size != 40 && size != 104) return fail(c, 87); /* ERROR_INVALID_PARAMETER */
    uint8_t *out = span(c, va, size, 1);
    if (!out) return -1;
    R86Monitor *m = c->bridge->monitors;
    while (m && m->token != token) m = m->next;
    if (!m) return fail(c, 1461); /* ERROR_INVALID_MONITOR_HANDLE */
#ifdef _WIN32
    MONITORINFOEXW native = {0};
    native.cbSize = size;
    if (!GetMonitorInfoW((HMONITOR)m->native, (MONITORINFO *)&native)) return fail(c, GetLastError());
    memcpy(out, &native, size);
#else
    memset(out + 4, 0, size - 4);
    r86_put_u32(out + 12, WIDTH); r86_put_u32(out + 16, HEIGHT);
    r86_put_u32(out + 28, WIDTH); r86_put_u32(out + 32, WORK_HEIGHT);
    r86_put_u32(out + 36, 1); /* MONITORINFOF_PRIMARY */
    if (size == 104) {
        const char device[] = "\\\\.\\DISPLAY1";
        for (size_t i = 0; i < sizeof device; ++i) out[40 + 2*i] = (uint8_t)device[i];
    }
#endif
    *c->value = 1;
    return 1;
}

static int cursor(Call *c)
{
    uint32_t va = pe_u32(c->args);
    uint8_t *out = span(c, va, 8, 1);
    if (!out) return -1;
    R86MonitorBridge *bridge = c->bridge;
    if (bridge->guest_cursor_set) {
        r86_put_u32(out, bridge->cursor_x);
        r86_put_u32(out + 4, bridge->cursor_y);
        *c->value = 1;
        return 1;
    }
#ifdef _WIN32
    POINT pt;
    if (!GetCursorPos(&pt)) return fail(c, GetLastError());
    r86_put_u32(out, (uint32_t)pt.x); r86_put_u32(out + 4, (uint32_t)pt.y);
#else
    r86_put_u32(out, WIDTH / 2); r86_put_u32(out + 4, HEIGHT / 2);
#endif
    *c->value = 1;
    return 1;
}

static int work_area(Call *c)
{
    uint8_t *out = span(c, pe_u32(c->args + 8), 16, 1);
    if (!out) return -1;
#ifdef _WIN32
    RECT native;
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &native, 0)) return fail(c, GetLastError());
    memcpy(out, &native, 16);
#else
    r86_put_u32(out, 0); r86_put_u32(out + 4, 0);
    r86_put_u32(out + 8, WIDTH); r86_put_u32(out + 12, WORK_HEIGHT);
#endif
    *c->value = 1;
    return 1;
}

static int wheel_lines(Call *c)
{
    uint8_t *out = span(c, pe_u32(c->args + 8), 4, 1);
    if (!out) return -1;
#ifdef _WIN32
    UINT lines;
    if (!SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0)) return fail(c, GetLastError());
#else
    unsigned lines = 3; /* Headless desktop uses three text lines per wheel notch. */
#endif
    r86_put_u32(out, lines);
    *c->value = 1;
    return 1;
}

static int nonclient_metrics(Call *c)
{
    uint32_t va = pe_u32(c->args + 8), size = pe_u32(c->args + 4);
    if (!va || (size != 500 && size != 504)) return fail(c, 87);
    const uint8_t *header = span(c, va, 4, 0);
    if (!header) return -1;
    if (pe_u32(header) != size) return fail(c, 87);
    uint8_t *out = span(c, va, size, 1);
    if (!out) return -1;
#ifdef _WIN32
    NONCLIENTMETRICSW native = {.cbSize = sizeof native};
    if (!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof native, &native, 0))
        return fail(c, GetLastError());
    memcpy(out, &native, size);
#else
    /* Match the headless desktop metrics and supply usable LOGFONTW records. */
    static const struct { unsigned offset, size; } fields[] = {
        {4, 1}, {8, 17}, {12, 17}, {16, 23}, {20, 23}, {116, 16}, {120, 16}, {216, 19}, {220, 19}
    };
    static const unsigned fonts[] = {24, 124, 224, 316, 408};
    memset(out, 0, size);
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i)
        r86_put_u32(out + fields[i].offset, fields[i].size);
    for (unsigned i = 0; i < sizeof fonts / sizeof fonts[0]; ++i) {
        uint8_t *font = out + fonts[i];
        const char face[] = "Segoe UI";
        r86_put_u32(font, (uint32_t)-12);
        r86_put_u32(font + 16, 400);
        font[23] = 1; /* DEFAULT_CHARSET */
        for (size_t j = 0; j < sizeof face - 1; ++j) font[28 + 2*j] = (uint8_t)face[j];
    }
#endif
    r86_put_u32(out, size);
    *c->value = 1;
    return 1;
}

int r86_monitor_dispatch(R86MonitorBridge *bridge, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value)
{
    Operation op = operation(name);
    if (op == UNKNOWN) return 0;
    uint32_t n = exports[op].words;
    Call c = {.bridge = bridge, .value = value};
    c.args = span(&c, args_va, n * 4, 0);
    if (!c.args || *argc < n) { *value = args_va; return -1; }
    uint32_t index = pe_u32(c.args);
    if (op == PARAMETER && index != 0x29 && index != 0x30 && index != 0x68) return 0;
    *value = 0;
    *argc = n;
    if (op == FROM_POINT || op == FROM_RECT) return selection(&c, op);
    if (op == INFO) return info(&c);
    if (op == CURSOR) return cursor(&c);
    if (op == SET_CURSOR) {
        bridge->cursor_x = index;
        bridge->cursor_y = pe_u32(c.args + 4);
        bridge->guest_cursor_set = 1;
        *value = 1;
        return 1;
    }
    if (op == PARAMETER) {
        if (index == 0x29) return nonclient_metrics(&c);
        return index == 0x30 ? work_area(&c) : wheel_lines(&c);
    }
#ifdef _WIN32
    *value = op == COLOR ? GetSysColor((int)index) : (uint32_t)GetSystemMetrics((int)index);
#else
    if (op == METRIC) return metric((int32_t)index, value);
    *value = color(index);
#endif
    return 1;
}

void r86_monitor_close(R86MonitorBridge *bridge)
{
    /* HMONITOR belongs to Windows; only the guest-token registry is owned. */
    while (bridge->monitors) {
        R86Monitor *m = bridge->monitors;
        bridge->monitors = m->next;
        free(m);
    }
}
