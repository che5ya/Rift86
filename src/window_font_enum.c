#include "window_gdi_internal.h"
#include "win86_adapter.h"

#include <string.h>

enum { FONT_BYTES = 92, METRIC_BYTES = 60, FACE_UNITS = 32 };

typedef struct {
    R86WindowBridge *window;
    uint8_t *scratch;
    uint32_t buffer, proc, parameter;
} Enumeration;

static int deliver(Enumeration *call, uint32_t type)
{
    const uint32_t args[] = {call->buffer, call->buffer + FONT_BYTES, type, call->parameter};
    R86Win86Outcome out = r86_win86_callback(call->proc, args);
    if (out.result.status == R86_RETURNED) return (int32_t)out.cpu.eax;
    if (call->window->callback_error.status == R86_RETURNED)
        call->window->callback_error = out.result;
    return 0;
}

#ifdef _WIN32
_Static_assert(sizeof(LOGFONTW) == FONT_BYTES && sizeof(TEXTMETRICW) == METRIC_BYTES,
               "EnumFontsW uses fixed-width layouts");

static int CALLBACK font_proc(const LOGFONTW *font, const TEXTMETRICW *metric, DWORD type, LPARAM data)
{
    Enumeration *call = (Enumeration *)data;
    memcpy(call->scratch, font, FONT_BYTES);
    memcpy(call->scratch + FONT_BYTES, metric, METRIC_BYTES);
    return deliver(call, type);
}
#else
static int headless_fonts(Enumeration *call, const uint16_t *want)
{
    static const uint16_t faces[][FACE_UNITS] = {
        {'C','o','n','s','o','l','a','s'}, {'L','u','c','i','d','a',' ','C','o','n','s','o','l','e'},
        {'C','o','u','r','i','e','r',' ','N','e','w'}
    };
    int result = 0;
    for (unsigned font = 0; font < sizeof faces / sizeof faces[0]; ++font) {
        if (want && memcmp(want, faces[font], sizeof faces[font])) continue;
        memcpy(call->scratch + 28, faces[font], sizeof faces[font]);
        result = deliver(call, 4); /* TRUETYPE_FONTTYPE */
        if (!result) return 0;
    }
    return result;
}
#endif

int r86_gdi_enum_fonts(R86GdiBridge *gdi, const uint32_t *a, uint32_t *value)
{
    *value = 0;
    const R86GdiObject *dc = r86_gdi_dc(gdi, a[0]);
    if (!dc || !a[2]) return 1;
    R86WindowBridge *w = gdi->window;
    uint16_t face[FACE_UNITS] = {0};
    if (a[1]) {
        int read = r86_window_text(w, a[1], face, FACE_UNITS, value);
        if (read != 1) return read < 0 ? -1 : 1;
    }
    uint32_t address = r86_process_alloc_local(w->process, FONT_BYTES + METRIC_BYTES);
    if (!address) return 1;
    uint8_t *scratch = r86_process_span(w->process, address, FONT_BYTES + METRIC_BYTES, 1);
    memset(scratch, 0, FONT_BYTES + METRIC_BYTES);
    Enumeration call = {w, scratch, address, a[2], a[3]};
#ifdef _WIN32
    *value = (uint32_t)EnumFontsW((HDC)dc->native, a[1] ? (const WCHAR *)face : NULL,
                                   font_proc, (LPARAM)&call);
#else
    *value = (uint32_t)headless_fonts(&call, a[1] ? face : NULL);
#endif
    r86_process_free_local(w->process, address);
    return w->callback_error.status == R86_RETURNED ? 1 : -1;
}
