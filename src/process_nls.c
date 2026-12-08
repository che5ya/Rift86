#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "process_nls.h"
#include "pe_bytes.h"

#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <locale.h>
#include <wctype.h>
#endif

enum { LOWERCASE = 0x100, UPPERCASE = 0x200, SORTKEY = 0x400,
       LINGUISTIC = 0x01000000, MAP_HASH = 0x00040000, SORT_HANDLE = 0x20000000 };

typedef struct {
    const uint8_t *bytes;
    unsigned units;
} Text;

static int fail(R86LocaleCall *c, uint32_t error)
{
    *c->value = 0;
    c->b->last_error = error;
    return 1;
}

static int fault(R86LocaleCall *c, uint32_t va)
{
    *c->value = va;
    return -1;
}

static Text source_text(const R86Process *p, uint32_t va, int32_t count)
{
    const uint8_t *in = r86_process_span(p, va, count < 0 ? 2 : (size_t)count * 2, 0);
    if (!in) return (Text){0};
    if (count > 0) return (Text){in, (unsigned)count};
    size_t available = (p->image->size - (va - p->image->base)) / 2;
    for (unsigned i = 0; i < available && i < INT_MAX; ++i)
        if (!pe_u16(in + 2u * i)) return (Text){in, i + 1};
    return (Text){0};
}

typedef struct {
    uint32_t locale, flags;
    Text source;
    void *output;
    int capacity;
} Mapping;

#ifdef _WIN32
static WCHAR *copy_wide(Text text)
{
    size_t bytes = (size_t)text.units * sizeof(WCHAR);
    WCHAR *aligned = malloc(bytes ? bytes : sizeof *aligned);
    if (aligned && bytes) memcpy(aligned, text.bytes, bytes);
    else if (aligned) *aligned = 0;
    return aligned;
}

static uint32_t nls_error(void)
{
    DWORD error = GetLastError();
    return error ? error : ERROR_INVALID_PARAMETER;
}

static uint32_t classify(uint32_t type, Text source, uint16_t *result)
{
    WCHAR *aligned = copy_wide(source);
    if (!aligned) return 8;
    uint32_t error = GetStringTypeW(type, aligned, (int)source.units, result) ? 0 : nls_error();
    free(aligned);
    return error;
}

static uint32_t map_text(const Mapping *map, uint32_t *length)
{
    WCHAR *aligned = copy_wide(map->source);
    if (!aligned) return 8;
    int count = LCMapStringW(map->locale, map->flags, aligned, (int)map->source.units,
                             map->output, map->capacity);
    uint32_t error = count ? 0 : nls_error();
    free(aligned);
    *length = (uint32_t)count;
    return error;
}

static uint32_t compare_text(R86LocaleCall *c, Text left, Text right)
{
    WCHAR *first = copy_wide(left), *second = copy_wide(right);
    uint32_t error = 8;
    if (first && second) {
        *c->value = CompareStringW(c->a[0], c->a[1], first, (int32_t)c->a[3], second, (int32_t)c->a[5]);
        error = *c->value ? 0 : nls_error();
    }
    free(first);
    free(second);
    return error;
}
#else
static uint16_t portable_type(uint16_t ch, locale_t locale)
{
    uint16_t flags = (iswupper_l(ch, locale) ? 1 : 0) | (iswlower_l(ch, locale) ? 2 : 0) |
        (iswdigit_l(ch, locale) ? 4 : 0) | (iswspace_l(ch, locale) ? 8 : 0) |
        (iswpunct_l(ch, locale) ? 0x10 : 0) | (iswcntrl_l(ch, locale) ? 0x20 : 0) |
        (iswblank_l(ch, locale) ? 0x40 : 0) | (iswxdigit_l(ch, locale) ? 0x80 : 0) |
        (iswalpha_l(ch, locale) ? 0x100 : 0);
    return (uint16_t)(flags | (flags || iswprint_l(ch, locale) ? 0x200 : 0));
}

static uint32_t classify(uint32_t type, Text source, uint16_t *result)
{
    if (type != 1) return 120;
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!locale) return 120;
    for (unsigned i = 0; i < source.units; ++i)
        result[i] = portable_type(pe_u16(source.bytes + 2u * i), locale);
    freelocale(locale);
    return 0;
}

static uint32_t map_text(const Mapping *map, uint32_t *length)
{
    uint32_t casing = map->flags & ~(uint32_t)LINGUISTIC;
    if (casing != LOWERCASE && casing != UPPERCASE) return 120;
    uint32_t lcid = map->locale;
    if (lcid && lcid != 0x7f && lcid != 0x0409 && lcid != 0x0400 && lcid != 0x0800) return 120;
    *length = map->source.units;
    if (!map->capacity) return 0;
    if ((unsigned)map->capacity < *length) return 122;
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!locale) return 120;
    uint16_t *out = map->output;
    for (unsigned i = 0; i < *length; ++i) {
        uint16_t ch = pe_u16(map->source.bytes + 2u * i);
        wint_t mapped = casing == LOWERCASE ? towlower_l(ch, locale) : towupper_l(ch, locale);
        out[i] = mapped <= UINT16_MAX ? (uint16_t)mapped : ch;
    }
    freelocale(locale);
    return 0;
}

static unsigned next_unit(Text *text, locale_t locale, bool fold)
{
    while (text->units) {
        uint16_t ch = pe_u16(text->bytes);
        text->bytes += 2;
        --text->units;
        if (ch) return fold ? (unsigned)towlower_l(ch, locale) : ch;
    }
    return 0;
}

static uint32_t compare_text(R86LocaleCall *c, Text left, Text right)
{
    uint32_t lcid = c->a[0];
    if (lcid != 0x7f && lcid != 0x0409 && lcid != 0x0400 && lcid != 0x0800) return 87;
    if (c->a[1] & ~UINT32_C(1)) return 1004; /* NORM_IGNORECASE */
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!locale) return 120;
    unsigned first, second;
    do {
        first = next_unit(&left, locale, c->a[1] != 0);
        second = next_unit(&right, locale, c->a[1] != 0);
    } while (first && first == second);
    freelocale(locale);
    *c->value = first < second ? 1 : first > second ? 3 : 2;
    return 0;
}
#endif

int r86_nls_type(R86LocaleCall *c)
{
    uint32_t type = c->a[0], src = c->a[1], dst = c->a[3];
    int32_t count = (int32_t)c->a[2];
    if (type != 1 && type != 2 && type != 4) return fail(c, 1004);
    if (!src || !dst || src == dst || !count) return fail(c, 87);
    Text text = source_text(c->b->process, src, count);
    if (!text.units) return fault(c, src);
    size_t bytes = (size_t)text.units * 2;
    uint8_t *out = r86_process_span(c->b->process, dst, bytes, 1);
    if (!out) return fault(c, dst);
    uint16_t *result = malloc(bytes);
    if (!result) return fail(c, 8);
    uint32_t error = classify(type, text, result);
    if (!error) memcpy(out, result, bytes);
    free(result);
    if (error) return fail(c, error);
    *c->value = 1;
    return 1;
}

int r86_nls_map(R86LocaleCall *c)
{
    uint32_t src = c->a[2], dst = c->a[4], flags = c->a[1];
    int32_t count = (int32_t)c->a[3], capacity = (int32_t)c->a[5];
    if (!src || !count || capacity < 0) return fail(c, 87);
    if (flags & (MAP_HASH | SORT_HANDLE)) return fail(c, 1004);
    if (capacity && !dst) return fail(c, 122);
    if (capacity && src == dst && (!(flags & (LOWERCASE | UPPERCASE)) || (flags & SORTKEY)))
        return fail(c, 87);
    Text text = source_text(c->b->process, src, count);
    if (!text.units) return fault(c, src);
    size_t width = flags & SORTKEY ? 1 : 2;
    size_t bytes = (size_t)capacity * width;
    uint8_t *out = bytes ? r86_process_span(c->b->process, dst, bytes, 1) : NULL;
    if (bytes && !out) return fault(c, dst);
    void *result = bytes ? malloc(bytes) : NULL;
    if (bytes && !result) return fail(c, 8);
    Mapping map = {.locale=c->a[0], .flags=flags, .source=text, .output=result, .capacity=capacity};
    uint32_t length = 0, error = map_text(&map, &length);
    if (!error && bytes && length > (uint32_t)capacity) error = 122;
    if (!error && bytes) memcpy(out, result, width * length);
    free(result);
    if (error) return fail(c, error);
    *c->value = length;
    return 1;
}

int r86_nls_compare(R86LocaleCall *c)
{
    Text text[2];
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t va = c->a[2 + 2 * i];
        int32_t count = (int32_t)c->a[3 + 2 * i];
        if (!va || count < -1) return fail(c, 87);
        if (!count) { text[i] = (Text){0}; continue; }
        text[i] = source_text(c->b->process, va, count);
        if (!text[i].units) return fault(c, va);
    }
    uint32_t error = compare_text(c, text[0], text[1]);
    return error ? fail(c, error) : 1;
}
