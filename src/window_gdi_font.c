#include "window_gdi_internal.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>

enum { FONT_A_BYTES = 60, FONT_W_BYTES = 92, METRIC_BYTES = 60, SIZE_BYTES = 8 };
#ifdef _WIN32
_Static_assert(sizeof(LOGFONTA) == FONT_A_BYTES && sizeof(LOGFONTW) == FONT_W_BYTES,
               "LOGFONT consists of fixed-width fields");
_Static_assert(sizeof(TEXTMETRICW) == METRIC_BYTES && sizeof(SIZE) == SIZE_BYTES,
               "TEXTMETRICW and SIZE consist of fixed-width fields");
#endif

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static int create_font(R86GdiBridge *gdi, int wide, uint32_t address, uint32_t *value)
{
    size_t bytes = wide ? FONT_W_BYTES : FONT_A_BYTES;
    const uint8_t *guest = r86_process_span(gdi->window->process, address, bytes, 0);
    if (!guest) return fault(value, address);
    uintptr_t font = 1;
#ifdef _WIN32
    if (wide) {
        LOGFONTW parameters;
        memcpy(&parameters, guest, sizeof parameters);
        parameters.lfFaceName[LF_FACESIZE - 1] = 0;
        font = (uintptr_t)CreateFontIndirectW(&parameters);
    } else {
        LOGFONTA parameters;
        memcpy(&parameters, guest, sizeof parameters);
        parameters.lfFaceName[LF_FACESIZE - 1] = 0;
        font = (uintptr_t)CreateFontIndirectA(&parameters);
    }
#endif
    R86GdiObject *object = font ? r86_gdi_track(gdi, FONT, font, 0) : NULL;
#ifdef _WIN32
    if (font && !object) DeleteObject((HGDIOBJ)font);
#else
    if (object) {
        int32_t height = (int32_t)pe_u32(guest);
        uint32_t pixels = height < 0 ? 0u - (uint32_t)height : (uint32_t)height;
        object->font_height = pixels && pixels <= 16384 ? pixels : 16;
    }
#endif
    *value = object ? object->id : 0;
    return 1;
}

#ifndef _WIN32
static uint32_t font_height(R86GdiBridge *gdi, const R86GdiObject *dc)
{
    const R86GdiObject *font = r86_gdi_find(gdi, dc->selected_font);
    return font && font->kind == FONT ? font->font_height : 16;
}
#endif

static int metrics(R86GdiBridge *gdi, R86GdiObject *dc, uint32_t address, uint32_t *value)
{
    uint8_t *out = r86_process_span(gdi->window->process, address, METRIC_BYTES, 1);
    if (!out) return fault(value, address);
#ifdef _WIN32
    TEXTMETRICW result = {0};
    if (!GetTextMetricsW((HDC)dc->native, &result)) return 1;
    memcpy(out, &result, sizeof result);
#else
    uint32_t h = font_height(gdi, dc);
    memset(out, 0, METRIC_BYTES);
    const uint32_t values[] = {h, h - h / 4, h / 4, 0, 0, (h + 1) / 2, h, 400, 0, 96, 96};
    for (unsigned i = 0; i < sizeof values / sizeof values[0]; ++i) r86_put_u32(out + i * 4, values[i]);
    out[44] = 32; out[46] = 255; out[48] = '?'; out[50] = 32;
#endif
    *value = 1;
    return 1;
}

static int text_size(R86GdiBridge *gdi, R86GdiObject *dc, R86GdiOp op, const uint32_t *a, uint32_t *value)
{
    if (a[2] > 32767) return 1;
    R86Process *p = gdi->window->process;
    size_t unit = op == TEXT_SIZE_W ? 2 : 1;
    const uint8_t *text = a[2] ? r86_process_span(p, a[1], unit * a[2], 0) : (const uint8_t *)"";
    if (!text) return fault(value, a[1]);
    uint8_t *out = r86_process_span(p, a[3], SIZE_BYTES, 1);
    if (!out) return fault(value, a[3]);
#ifdef _WIN32
    /* Win32 can consume an aligned copy even if x86 used an odd address. */
    size_t bytes = unit * a[2];
    void *native = malloc(bytes + unit);
    if (!native) return 1;
    memcpy(native, text, bytes);
    memset((uint8_t *)native + bytes, 0, unit);
    SIZE size;
    BOOL ok = op == TEXT_SIZE_W
        ? GetTextExtentPoint32W((HDC)dc->native, (const WCHAR *)native, (int)a[2], &size)
        : GetTextExtentPoint32A((HDC)dc->native, (const char *)native, (int)a[2], &size);
    free(native);
    if (!ok) return 1;
    r86_put_u32(out, (uint32_t)size.cx);
    r86_put_u32(out + 4, (uint32_t)size.cy);
#else
    uint32_t height = font_height(gdi, dc);
    r86_put_u32(out, a[2] * ((height + 1) / 2));
    r86_put_u32(out + 4, height);
#endif
    *value = 1;
    return 1;
}

int r86_gdi_font(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a, uint32_t *value)
{
    *value = 0;
    if (op == CREATE_FONT_A || op == CREATE_FONT_W) return create_font(gdi, op == CREATE_FONT_W, a[0], value);
    R86GdiObject *dc = r86_gdi_dc(gdi, a[0]);
    if (!dc) return 1;
    if (op == FONT_METRICS) return metrics(gdi, dc, a[1], value);
    return text_size(gdi, dc, op, a, value);
}
