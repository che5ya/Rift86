/* Marshal the public fields of an i386 PAINTSTRUCT. The native paint session
 * and its reserved fields stay on the host until EndPaint. */
#include "window_gdi_internal.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>

enum { PAINT32_BYTES = 64 };
struct R86PaintSession {
    uint32_t guest_owner;
#ifdef _WIN32
    PAINTSTRUCT native;
#endif
};

static uint32_t begin_paint(R86Window *w, R86GdiBridge *gdi, uint8_t *out)
{
    struct R86PaintSession *session = calloc(1, sizeof *session);
    if (!session) return 0;
    R86GdiObject *dc = r86_gdi_track(gdi, WINDOW_DC, 0, w->hwnd);
    if (!dc) { free(session); return 0; }
    dc->paint = session;
    session->guest_owner = w->hwnd;
#ifdef _WIN32
    dc->native = (uintptr_t)BeginPaint(w->host.window, &session->native);
    if (!dc->native) { r86_gdi_forget(gdi, dc); return 0; }
    const RECT *rect = &session->native.rcPaint;
    const uint32_t fields[] = {dc->id, session->native.fErase != 0, (uint32_t)rect->left,
        (uint32_t)rect->top, (uint32_t)rect->right, (uint32_t)rect->bottom};
#else
    dc->native = 1;
    const uint32_t fields[] = {dc->id, 0, 0, 0, (uint32_t)w->width, (uint32_t)w->height};
#endif
    memset(out, 0, PAINT32_BYTES);
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i)
        r86_put_u32(out + 4 * i, fields[i]);
    return dc->id;
}

int r86_gdi_end_paint(R86Window *w, R86GdiObject *dc)
{
#ifdef _WIN32
    return EndPaint(w->host.window, &dc->paint->native) != 0;
#else
    (void)w; (void)dc;
    return 1;
#endif
}

static uint32_t end_paint(R86Window *w, R86GdiBridge *gdi, const uint8_t *in)
{
    R86GdiObject *dc = r86_gdi_dc(gdi, pe_u32(in));
    if (!dc || !dc->paint || dc->paint->guest_owner != w->hwnd) return 0;
    uint32_t result = r86_gdi_end_paint(w, dc);
    r86_gdi_forget_dc(gdi, dc);
    return result;
}

int r86_gdi_window_paint(R86GdiBridge *gdi, const char *name, uint32_t va,
                          uint32_t *argc, uint32_t *value)
{
    if (!strcmp(name, "GetUpdateRgn")) {
        const uint8_t *args = r86_process_span(gdi->window->process, va, 12, 0);
        if (*argc < 3 || !args) { *value = va; return -1; }
        *argc = 3;
        *value = 0;
        R86Window *w = r86_window_lookup(gdi->window, pe_u32(args));
        R86GdiObject *region = r86_gdi_find(gdi, pe_u32(args + 4));
        if (w && region && region->kind == GDI_REGION) {
#ifdef _WIN32
            *value = (uint32_t)GetUpdateRgn(w->host.window, (HRGN)region->native, pe_u32(args + 8) != 0);
#else
            *value = 2; /* SIMPLEREGION */
#endif
        }
        return 1;
    }
    int begin = !strcmp(name, "BeginPaint");
    if (!begin && strcmp(name, "EndPaint")) return 0;
    R86Process *p = gdi->window->process;
    const uint8_t *args = r86_process_span(p, va, 8, 0);
    if (!args || *argc < 2) { *value = va; return -1; }
    *argc = 2;
    *value = 0;
    R86Window *w = r86_window_lookup(gdi->window, pe_u32(args));
    if (!w) return 1;
    uint32_t address = pe_u32(args + 4);
    uint8_t *ps = r86_process_span(p, address, PAINT32_BYTES, begin);
    if (!ps) { *value = address; return -1; }
    *value = begin ? begin_paint(w, gdi, ps) : end_paint(w, gdi, ps);
    return 1;
}
