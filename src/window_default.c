/* Default window processing for messages with explicit guest/host contracts. */
#include "window_gdi_internal.h"

#include <stdio.h>

enum {
    SET_TEXT = 0x000c, GET_TEXT = 0x000d, GET_TEXT_LENGTH = 0x000e,
    ERASE_BACKGROUND = 0x0014, NOTIFY_FORMAT = 0x0055, NC_CREATE = 0x0081
};

static int scalar_message(uint32_t msg, uint32_t lp)
{
    switch (msg) {
    case 0x0006: /* WM_ACTIVATE: no peer HWND */
    case 0x0007: /* WM_SETFOCUS: no peer HWND */
    case 0x0008: /* WM_KILLFOCUS: no peer HWND */
    case 0x0111: /* WM_COMMAND: menu or accelerator */
        return !lp;
    case 0x0086: /* WM_NCACTIVATE: special LPARAMs only */
        return !lp || lp == UINT32_MAX;
    case 0x0000: /* WM_NULL */
    case 0x0003: /* WM_MOVE */
    case 0x0005: /* WM_SIZE */
    case 0x000a: /* WM_ENABLE */
    case 0x000f: /* WM_PAINT */
    case 0x0018: /* WM_SHOWWINDOW */
    case 0x001c: /* WM_ACTIVATEAPP: thread ID */
    case 0x0084: /* WM_NCHITTEST */
    case 0x0200: /* WM_MOUSEMOVE */
    case 0x0201: case 0x0202: case 0x0203: /* Left button */
    case 0x0204: case 0x0205: /* WM_RBUTTONDOWN / WM_RBUTTONUP */
    case 0x020a: case 0x020e: /* WM_MOUSEWHEEL / WM_MOUSEHWHEEL */
    case 0x02a3: /* WM_MOUSELEAVE */
    case 0x031e: /* WM_DWMCOMPOSITIONCHANGED */
        return 1;
    default:
        return 0;
    }
}

static uint32_t erase_background(R86Window *w, uint32_t id)
{
    R86GdiObject *dc = w->bridge->gdi ? r86_gdi_dc(w->bridge->gdi, id) : NULL;
    if (!dc) return 0;
#ifdef _WIN32
    return (uint32_t)DefWindowProcW(w->host.window, WM_ERASEBKGND, (WPARAM)dc->native, 0);
#else
    return w->wc && w->wc->background;
#endif
}

int r86_window_default(R86Window *w, const uint32_t *a, uint32_t *value)
{
    uint32_t msg = a[1];
    if (msg == NC_CREATE) { *value = 1; return 1; }
    if (msg == 1 || msg == 2 || msg == 0x82 || msg >= 0x0400) return 1;
    if (msg == SET_TEXT) return r86_window_write_text(w, a[3], value);
    if (msg == GET_TEXT) return r86_window_read_text(w, a[3], a[2], value);
    if (msg == GET_TEXT_LENGTH) { *value = r86_window_text_length(w); return 1; }
    if (msg == ERASE_BACKGROUND) { *value = erase_background(w, a[2]); return 1; }
    if (msg == NOTIFY_FORMAT && a[3] == 3) { *value = 2; return 1; } /* NF_QUERY / NFR_UNICODE */
    if (scalar_message(msg, a[3]) || r86_window_host_control_key(msg, a[2], a[3])) {
#ifdef _WIN32
        *value = (uint32_t)DefWindowProcW(w->host.window, msg, a[2], (LPARAM)(int32_t)a[3]);
#else
        if (msg == 0x84) *value = 1; /* HTCLIENT in the headless window. */
#endif
        return 1;
    }
    if (w->bridge->trace)
        fprintf(stderr, "stage=window status=unsupported-default message=0x%04x\n", (unsigned)msg);
    return 0;
}
