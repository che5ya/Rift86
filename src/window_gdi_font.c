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

typedef struct {
    uint8_t *out, *fit, *widths; /* Fixed-size guest DWORDs, possibly unaligned. */
} ExtentOutput;

static int text_extent(R86GdiBridge *gdi, R86GdiObject *dc, R86GdiOp op, const uint32_t *a, uint32_t *value)
{
    uint32_t count = a[2];
    if (count > 32767 || a[3] > INT32_MAX) return 1;
    R86Process *p = gdi->window->process;
    size_t unit = op == TEXT_EXTENT_W ? 2 : 1;
    const uint8_t *text = count ? r86_process_span(p, a[1], count * unit, 0) : (const uint8_t *)"";
    if (!text) return fault(value, a[1]);
    ExtentOutput guest = {
        .out = r86_process_span(p, a[6], 8, 1),
        .fit = a[4] ? r86_process_span(p, a[4], 4, 1) : NULL,
        .widths = a[5] && count ? r86_process_span(p, a[5], count * 4, 1) : NULL
    };
    if (!guest.out) return fault(value, a[6]);
    if (a[4] && !guest.fit) return fault(value, a[4]);
    if (a[5] && count && !guest.widths) return fault(value, a[5]);
#ifdef _WIN32
    void *copy = malloc((count + 1) * unit);
    INT *widths = guest.widths ? calloc(count, sizeof *widths) : NULL;
    if (!copy || (guest.widths && !widths)) { free(copy); free(widths); return 1; }
    memcpy(copy, text, count * unit);
    memset((uint8_t *)copy + count * unit, 0, unit);
    INT fit = 0;
    SIZE size = {0};
    BOOL ok = op == TEXT_EXTENT_W
        ? GetTextExtentExPointW((HDC)dc->native, copy, (int)count, (int)a[3],
                                guest.fit ? &fit : NULL, widths, &size)
        : GetTextExtentExPointA((HDC)dc->native, copy, (int)count, (int)a[3],
                                guest.fit ? &fit : NULL, widths, &size);
    if (ok) {
        r86_put_u32(guest.out, (uint32_t)size.cx);
        r86_put_u32(guest.out + 4, (uint32_t)size.cy);
        uint32_t measured = guest.fit && fit >= 0 && (uint32_t)fit <= count ? (uint32_t)fit : count;
        if (guest.fit) r86_put_u32(guest.fit, measured);
        if (widths)
            for (unsigned i = 0; i < measured; ++i) r86_put_u32(guest.widths + 4*i, (uint32_t)widths[i]);
    }
    free(widths); free(copy);
    *value = ok != 0;
#else
    uint32_t h = font_height(gdi, dc), w = (h + 1) / 2;
    uint32_t fit = a[3] / w;
    if (!guest.fit || fit > count) fit = count;
    if (guest.fit) r86_put_u32(guest.fit, fit);
    if (guest.widths)
        for (unsigned i = 0; i < fit; ++i) r86_put_u32(guest.widths + 4*i, (i + 1) * w);
    r86_put_u32(guest.out, count * w);
    r86_put_u32(guest.out + 4, h);
    *value = 1;
#endif
    return 1;
}

static int formatted_text(R86GdiBridge *gdi, R86GdiObject *dc, const uint32_t *a, uint32_t *value)
{
    int32_t count = (int32_t)a[2];
    uint32_t flags = a[4];
    if (!count || count < -1 || count > 32767 || (flags & 0x10000)) return 1; /* DT_MODIFYSTRING */
    R86Process *p = gdi->window->process;
    uint8_t *rect = r86_process_span(p, a[3], 16, 1);
    if (!rect) return fault(value, a[3]);
    uint16_t *text = NULL;
    if (count == -1) {
        int status = r86_window_dup_text(gdi->window, a[1], &text, value);
        if (status != 1) return status < 0 ? -1 : 1;
        for (count = 0; text[count]; ++count) { }
    } else {
        const uint8_t *input = r86_process_span(p, a[1], (size_t)count * 2, 0);
        if (!input) return fault(value, a[1]);
        text = malloc(((size_t)count + 1) * sizeof *text);
        if (!text) return 1;
        for (int32_t i = 0; i < count; ++i) text[i] = pe_u16(input + 2*i);
        text[count] = 0;
    }
#ifdef _WIN32
    RECT native = {(int32_t)pe_u32(rect), (int32_t)pe_u32(rect + 4),
                   (int32_t)pe_u32(rect + 8), (int32_t)pe_u32(rect + 12)};
    R86GdiObject *bitmap = flags & DT_CALCRECT ? NULL : r86_gdi_prepare_bitmap(gdi, dc);
    *value = (uint32_t)DrawTextW((HDC)dc->native, (const WCHAR *)text, count, &native, flags);
    if (*value) r86_gdi_read_back(gdi, bitmap);
    const uint32_t fields[] = {(uint32_t)native.left, (uint32_t)native.top,
                               (uint32_t)native.right, (uint32_t)native.bottom};
    for (unsigned i = 0; i < 4; ++i) r86_put_u32(rect + 4*i, fields[i]);
#else
    if (count) {
        uint32_t h = font_height(gdi, dc);
        if (flags & 0x400) { /* DT_CALCRECT, headless single-line estimate. */
            r86_put_u32(rect + 8, pe_u32(rect) + (uint32_t)count * ((h + 1) / 2));
            r86_put_u32(rect + 12, pe_u32(rect + 4) + h);
        }
        *value = h;
    }
#endif
    free(text);
    return 1;
}

int r86_gdi_output_text(R86GdiBridge *gdi, R86GdiObject *dc, int wide, const uint32_t *a, uint32_t *value)
{
    unsigned count = a[6], options = a[3];
    if (count > 8192) return 1;
    R86Process *p = gdi->window->process;
    size_t bytes = count * (wide ? 2u : 1u);
    size_t advances = count * (options & 0x2000 ? 2u : 1u); /* ETO_PDY */
    const uint8_t *rect = a[4] ? r86_process_span(p, a[4], 16, 0) : NULL;
    const uint8_t *text = bytes ? r86_process_span(p, a[5], bytes, 0) : NULL;
    const uint8_t *dx = a[7] && advances ? r86_process_span(p, a[7], 4 * advances, 0) : NULL;
    if (a[4] && !rect) return fault(value, a[4]);
    if (bytes && !text) return fault(value, a[5]);
    if (a[7] && advances && !dx) return fault(value, a[7]);
#ifdef _WIN32
    void *copy = bytes ? malloc(bytes) : NULL;
    INT *spacing = dx ? malloc(advances * sizeof *spacing) : NULL;
    if ((bytes && !copy) || (dx && !spacing)) { free(copy); free(spacing); return 1; }
    if (copy) memcpy(copy, text, bytes);
    if (spacing)
        for (size_t i = 0; i < advances; ++i) spacing[i] = (int32_t)pe_u32(dx + 4*i);
    RECT clip;
    if (rect) clip = (RECT){(LONG)pe_u32(rect), (LONG)pe_u32(rect + 4),
                            (LONG)pe_u32(rect + 8), (LONG)pe_u32(rect + 12)};
    R86GdiObject *bitmap = r86_gdi_prepare_bitmap(gdi, dc);
    *value = wide ? ExtTextOutW((HDC)dc->native, (int)a[1], (int)a[2], options, rect ? &clip : NULL,
                                copy, count, spacing)
                  : ExtTextOutA((HDC)dc->native, (int)a[1], (int)a[2], options, rect ? &clip : NULL,
                                copy, count, spacing);
    if (*value) r86_gdi_read_back(gdi, bitmap);
    free(spacing);
    free(copy);
#else
    (void)dc;
    *value = 1;
#endif
    return 1;
}

int r86_gdi_font(R86GdiBridge *gdi, R86GdiOp op, const uint32_t *a, uint32_t *value)
{
    *value = 0;
    if (op == CREATE_FONT_A || op == CREATE_FONT_W) return create_font(gdi, op == CREATE_FONT_W, a[0], value);
    R86GdiObject *dc = r86_gdi_dc(gdi, a[0]);
    if (!dc) return 1;
    if (op == DRAW_TEXT) return formatted_text(gdi, dc, a, value);
    if (op == FONT_METRICS) return metrics(gdi, dc, a[1], value);
    if (op == TEXT_EXTENT_A || op == TEXT_EXTENT_W) return text_extent(gdi, dc, op, a, value);
    return text_size(gdi, dc, op, a, value);
}
