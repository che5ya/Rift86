#include "window_internal.h"
#include "window_gdi.h"
#include "pe_bytes.h"

#include <stddef.h>
#include <stdio.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#endif

R86ControlKind r86_window_control_kind(const uint16_t *name)
{
    static const char *const classes[] = {
        [R86_CONTROL_STATUS] = "msctls_statusbar32", [R86_CONTROL_TOOLBAR] = "toolbarwindow32",
        [R86_CONTROL_REBAR] = "rebarwindow32", [R86_CONTROL_LISTVIEW] = "syslistview32",
        [R86_CONTROL_STATIC] = "static", [R86_CONTROL_EDIT] = "edit",
        [R86_CONTROL_TAB] = "systabcontrol32"
    };
    for (unsigned kind = 1; kind < sizeof classes / sizeof classes[0]; ++kind) {
        size_t i = 0;
        while (name[i]) {
            uint16_t c = name[i];
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (c != (unsigned char)classes[kind][i]) break;
            ++i;
        }
        if (!name[i] && !classes[kind][i]) return (R86ControlKind)kind;
    }
    return R86_CONTROL_NONE;
}

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static int status(R86Window *w, const uint32_t *a, uint32_t *value)
{
    switch (a[1]) {
    case 5: /* WM_SIZE, recalculate the status bar from its parent. */
#ifdef _WIN32
        *value = (uint32_t)SendMessageW(w->host.window, WM_SIZE, a[2], (LPARAM)(int32_t)a[3]);
#endif
        return 1;
    case 0x409: /* SB_SIMPLE */
#ifdef _WIN32
        *value = (uint32_t)SendMessageW(w->host.window, SB_SIMPLE, a[2] != 0, 0);
#else
        w->status_simple = a[2] != 0;
#endif
        return 1;
    case 0x40e: /* SB_ISSIMPLE */
#ifdef _WIN32
        *value = (uint32_t)SendMessageW(w->host.window, SB_ISSIMPLE, 0, 0);
#else
        *value = w->status_simple;
#endif
        return 1;
    case 0x404: { /* SB_SETPARTS */
        if (!a[2] || a[2] > 256) return 1;
        const uint8_t *data = r86_process_span(w->bridge->process, a[3], a[2] * 4, 0);
        if (!data) return fault(value, a[3]);
#ifdef _WIN32
        int widths[256];
        for (unsigned i = 0; i < a[2]; ++i) widths[i] = (int32_t)pe_u32(data + i * 4);
        *value = SendMessageW(w->host.window, SB_SETPARTS, a[2], (LPARAM)widths) != 0;
#else
        w->status_parts = a[2];
        *value = 1;
#endif
        return 1;
    }
    case 0x40b: { /* SB_SETTEXTW */
        if (a[2] & 0x1000) return 0; /* SBT_OWNERDRAW needs an application callback. */
        uint16_t text[1024] = {0};
        if (a[3]) {
            int read = r86_window_text(w->bridge, a[3], text, sizeof text / sizeof text[0], value);
            if (read != 1) return read < 0 ? -1 : 1;
        }
#ifdef _WIN32
        *value = SendMessageW(w->host.window, SB_SETTEXTW, a[2], (LPARAM)text) != 0;
#else
        *value = (a[2] & 255) < w->status_parts || (a[2] & 255) == 255;
#endif
        return 1;
    }
    default: return 0;
    }
}

static int rebar_info(R86Window *w, uint32_t address, uint32_t *value)
{
    const uint8_t *data = r86_process_span(w->bridge->process, address, 12, 0);
    if (!data) return fault(value, address);
    if (pe_u32(data) != 12 || (pe_u32(data + 4) & ~UINT32_C(1))) return 1;
    uintptr_t images = 0;
    if ((pe_u32(data + 4) & 1) && !r86_gdi_image_handle(w->bridge->gdi, pe_u32(data + 8), &images))
        return 1;
#ifdef _WIN32
    REBARINFO info = {sizeof info, pe_u32(data + 4), (HIMAGELIST)images};
    *value = SendMessageW(w->host.window, RB_SETBARINFO, 0, (LPARAM)&info) != 0;
#else
    *value = 1;
#endif
    if (*value && (pe_u32(data + 4) & 1)) w->control_images[0] = pe_u32(data + 8);
    return 1;
}

#ifdef _WIN32
static void set_toolbar_band_size(REBARBANDINFOW *info, const R86Window *child)
{
    if (!child || child->host.control != R86_CONTROL_TOOLBAR ||
        !(info->fStyle & RBBS_FIXEDSIZE) || (info->fMask & RBBIM_SIZE)) return;
    SIZE preferred;
    if (!SendMessageW(child->host.window, TB_GETMAXSIZE, 0, (LPARAM)&preferred) ||
        preferred.cx <= 0 || preferred.cy <= 0) return;
    /* Legacy comctl32 can leave a fixed band with an initially zero-width toolbar. */
    info->fMask |= RBBIM_CHILDSIZE | RBBIM_SIZE;
    if (info->cxMinChild < (UINT)preferred.cx) info->cxMinChild = (UINT)preferred.cx;
    if (info->cyMinChild < (UINT)preferred.cy) info->cyMinChild = (UINT)preferred.cy;
    info->cx = info->cxMinChild;
}
#endif

static int insert_band(R86Window *w, const uint32_t *a, uint32_t *value)
{
    const uint8_t *data = r86_process_span(w->bridge->process, a[3], 48, 0);
    if (!data) return fault(value, a[3]);
    uint32_t bytes = pe_u32(data), mask = pe_u32(data + 4);
    enum { STYLE = 1, CHILD = 0x10, CHILD_SIZE = 0x20, SIZE = 0x40 };
    if (bytes < 48 || bytes > 128 || (mask & ~(STYLE | CHILD | CHILD_SIZE | SIZE))) return 1;
    if (!r86_process_span(w->bridge->process, a[3], bytes, 0)) return fault(value, a[3]);
    R86Window *child = (mask & CHILD) ? r86_window_lookup(w->bridge, pe_u32(data + 28)) : NULL;
    if ((mask & CHILD) && (!child || child == w || (child->parent != w->parent && child->parent != w->hwnd)))
        return 1;
#ifdef _WIN32
    REBARBANDINFOW info = {0};
    /* This bridge sends the original band fields. The v3 size is also
     * accepted by the system COMCTL32 version used without a v6 manifest. */
    info.cbSize = offsetof(REBARBANDINFOW, wID) + sizeof info.wID;
    info.fMask = mask;
    info.fStyle = pe_u32(data + 8);
    info.hwndChild = child ? child->host.window : NULL;
    info.cxMinChild = pe_u32(data + 32);
    info.cyMinChild = pe_u32(data + 36);
    info.cx = pe_u32(data + 40);
    set_toolbar_band_size(&info, child);
    *value = SendMessageW(w->host.window, RB_INSERTBANDW, (WPARAM)(INT_PTR)(int32_t)a[2], (LPARAM)&info) != 0;
    if (w->bridge->trace)
        fprintf(stderr, "stage=control action=rebar-insert result=%u mask=0x%x style=0x%x min=%ux%u width=%u bands=%ld\n",
                (unsigned)*value, info.fMask, info.fStyle, info.cxMinChild, info.cyMinChild, info.cx,
                (long)SendMessageW(w->host.window, RB_GETBANDCOUNT, 0, 0));
#else
    if (a[2] == UINT32_MAX || a[2] <= w->rebar_bands) {
        ++w->rebar_bands;
        if ((mask & CHILD_SIZE) && pe_u32(data + 36) <= INT32_MAX)
            w->height = (int32_t)pe_u32(data + 36);
        *value = 1;
    }
#endif
    return 1;
}

static int rebar(R86Window *w, const uint32_t *a, uint32_t *value)
{
    switch (a[1]) {
    case 0x404: return rebar_info(w, a[3], value); /* RB_SETBARINFO */
    case 0x40a: return insert_band(w, a, value); /* RB_INSERTBANDW */
    case 0x40c: case 0x41b: /* RB_GETBANDCOUNT / RB_GETBARHEIGHT */
#ifdef _WIN32
        *value = (uint32_t)SendMessageW(w->host.window, a[1], 0, 0);
#else
        *value = a[1] == 0x40c ? w->rebar_bands : (uint32_t)w->height;
#endif
        return 1;
    default: return 0;
    }
}

int r86_window_control_message(R86Window *w, const uint32_t *a, uint32_t *value)
{
    int handled = 0;
    *value = 0;
    if (a[1] == 0x0c) return r86_window_write_text(w, a[3], value); /* WM_SETTEXT */
    if (a[1] == 0x0d) return r86_window_read_text(w, a[3], a[2], value); /* WM_GETTEXT */
    if (a[1] == 0x0e) { *value = r86_window_text_length(w); return 1; }
    if (a[1] == 0x30) { /* WM_SETFONT */
        uintptr_t font;
        if (!r86_gdi_font_handle(w->bridge->gdi, a[2], &font)) return 1;
#ifdef _WIN32
        SendMessageW(w->host.window, WM_SETFONT, (WPARAM)font, a[3] != 0);
#else
        w->control_font = a[2];
        w->control_font_set = 1;
#endif
        return 1;
    }
    if (a[1] == 0x31 && !a[2] && !a[3]) { /* WM_GETFONT */
        uintptr_t font = 0;
#ifdef _WIN32
        font = (uintptr_t)SendMessageW(w->host.window, WM_GETFONT, 0, 0);
#else
        if (w->control_font_set) { *value = w->control_font; return 1; }
#endif
        *value = r86_gdi_control_font(w->bridge->gdi, font);
        return 1;
    }
    switch (w->host.control) {
    case R86_CONTROL_TOOLBAR: handled = r86_window_toolbar(w, a, value); break;
    case R86_CONTROL_STATUS: handled = status(w, a, value); break;
    case R86_CONTROL_REBAR: handled = rebar(w, a, value); break;
    case R86_CONTROL_EDIT: handled = r86_window_edit(w, a, value); break;
    case R86_CONTROL_TAB: handled = r86_window_tab(w, a, value); break;
    default: break;
    }
    if (!handled && w->bridge->trace)
        fprintf(stderr, "stage=control status=unsupported class=%u message=0x%04x\n",
                (unsigned)w->host.control, (unsigned)a[1]);
    return handled;
}
