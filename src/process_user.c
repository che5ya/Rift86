#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "process_user.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <locale.h>
#include <wctype.h>
#endif

/* Win86emu's user32_stub declares CharUpperW as stdcall/1 and CharPrevExA
 * as stdcall/4. Host routines receive characters or checked buffers. */
static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static uint32_t map_case(uint32_t scalar, bool upper)
{
    if (scalar < 128) {
        if (upper && scalar >= 'a' && scalar <= 'z') return scalar - ('a' - 'A');
        if (!upper && scalar >= 'A' && scalar <= 'Z') return scalar + ('a' - 'A');
        return scalar;
    }
#ifdef _WIN32
    WCHAR encoded[2];
    DWORD units = scalar > 0xffff ? 2 : 1;
    if (units == 2) {
        encoded[0] = (WCHAR)(0xd800 + ((scalar - 0x10000) >> 10));
        encoded[1] = (WCHAR)(0xdc00 + ((scalar - 0x10000) & 0x3ff));
    } else {
        encoded[0] = (WCHAR)scalar;
    }
    if ((upper ? CharUpperBuffW(encoded, units) : CharLowerBuffW(encoded, units)) != units)
        return scalar;
    if (units == 2)
        return 0x10000u + ((encoded[0] - 0xd800u) << 10) + (encoded[1] - 0xdc00u);
    return encoded[0];
#else
    /* Use the host Unicode tables without changing the process-wide locale. */
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!locale)
        return scalar;
    wint_t mapped = upper ? towupper_l((wint_t)scalar, locale) : towlower_l((wint_t)scalar, locale);
    freelocale(locale);
    return (uint32_t)mapped;
#endif
}

static bool is_upper(uint16_t ch)
{
#ifdef _WIN32
    return IsCharUpperW(ch) != 0;
#else
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!locale) return ch >= 'A' && ch <= 'Z';
    bool result = iswupper_l(ch, locale) != 0;
    freelocale(locale);
    return result;
#endif
}

static void put_unit(uint8_t *out, uint32_t unit)
{
    out[0] = (uint8_t)unit;
    out[1] = (uint8_t)(unit >> 8);
}

static void case_buffer(uint8_t *buffer, size_t bytes, bool upper)
{
    for (size_t i = 0; i < bytes; i += 2) {
        uint32_t scalar = pe_u16(buffer + i);
        if (scalar >= 0xd800 && scalar <= 0xdbff && i + 2 < bytes) {
            uint32_t low = pe_u16(buffer + i + 2);
            if (low >= 0xdc00 && low <= 0xdfff) {
                scalar = 0x10000 + ((scalar - 0xd800) << 10) + (low - 0xdc00);
                uint32_t mapped = map_case(scalar, upper);
                if (mapped >= 0x10000 && mapped <= 0x10ffff) {
                    put_unit(buffer + i, 0xd800 + ((mapped - 0x10000) >> 10));
                    put_unit(buffer + i + 2, 0xdc00 + ((mapped - 0x10000) & 0x3ff));
                }
                i += 2;
                continue;
            }
        }
        uint32_t mapped = map_case(scalar, upper);
        if (mapped <= 0xffff)
            put_unit(buffer + i, mapped);
    }
}

static int wide_end(R86Process *process, uint32_t at, uint32_t *end, uint32_t *value)
{
    for (;;) {
        const uint8_t *unit = r86_process_span(process, at, 2, 0);
        if (!unit)
            return fault(value, at);
        if (!pe_u16(unit))
            break;
        if (at > UINT32_MAX - 2)
            return fault(value, at);
        at += 2;
    }
    *end = at;
    return 1;
}

static int char_case(R86Process *process, uint32_t address, bool upper, uint32_t *value)
{
    if (address <= UINT16_MAX) {
        *value = map_case(address, upper);
        return 1;
    }
    uint32_t at;
    if (wide_end(process, address, &at, value) < 0) return -1;
    size_t bytes = at - address;
    if (bytes) {
        uint8_t *text = r86_process_span(process, address, bytes, 1);
        if (!text)
            return fault(value, address);
        case_buffer(text, bytes, upper);
    }
    *value = address;
    return 1;
}

static int lead_byte(unsigned page, unsigned byte)
{
#ifdef _WIN32
    return IsDBCSLeadByteEx(page, (BYTE)byte);
#else
    /* Linux models an SBCS ANSI/OEM default. These are the Windows DBCS lead
     * ranges for explicitly requested East Asian Windows code pages. */
    switch (page) {
    case 932: return (byte >= 0x81 && byte <= 0x9f) || (byte >= 0xe0 && byte <= 0xfc);
    case 936: case 949: case 950: return byte >= 0x81 && byte <= 0xfe;
    case 1361: return (byte >= 0x84 && byte <= 0xd3) || (byte >= 0xd8 && byte <= 0xde) ||
                      (byte >= 0xe0 && byte <= 0xf9);
    default: return 0;
    }
#endif
}

static int char_previous(R86Process *process, const uint8_t *args, uint32_t *value)
{
    unsigned page = pe_u16(args);
    uint32_t start = pe_u32(args + 4), current = pe_u32(args + 8);
    *value = start;
    if (current <= start)
        return 1;
    size_t bytes = current - start;
    const uint8_t *text = r86_process_span(process, start, bytes, 0);
    if (!text)
        return fault(value, start);
    for (size_t at = 0; at < bytes;) {
        *value = start + (uint32_t)at;
        if (!text[at])
            break;
        int pair = lead_byte(page, text[at]) && at + 1 < bytes && text[at + 1];
        at += pair ? 2 : 1;
    }
    return 1;
}

typedef enum { UPPER, LOWER, IS_UPPER, PREV_A, NEXT_W, PREV_W, UPPER_BUFFER } UserOp;
static const struct { const char *name; unsigned words; } exports[] = {
    [UPPER] = {"CharUpperW", 1}, [LOWER] = {"CharLowerW", 1},
    [IS_UPPER] = {"IsCharUpperW", 1}, [PREV_A] = {"CharPrevExA", 4},
    [NEXT_W] = {"CharNextW", 1}, [PREV_W] = {"CharPrevW", 2},
    [UPPER_BUFFER] = {"CharUpperBuffW", 2}
};

#ifndef _WIN32
static int combining(const uint8_t *text, size_t i, locale_t locale, wctype_t marks)
{
    uint16_t ch = pe_u16(text + i * 2);
    if (marks) return iswctype_l(ch, marks, locale);
    return ch >= 0x0300 && ch <= 0x036f;
}
#endif

/* Win32 walks 16-bit units, so a cursor can lie between two surrogate halves.
 * On Windows, delegate diacritic boundaries to the installed USER32 version. */
static int navigate(R86Process *p, UserOp op, const uint8_t *args, uint32_t *value)
{
    uint32_t start = pe_u32(args), end;
    uint32_t cur = op == PREV_W ? pe_u32(args + 4) : start;
    if (wide_end(p, start, &end, value) < 0) return -1;
    if (cur < start || cur > end || ((cur - start) & 1)) return fault(value, cur);
    const uint8_t *text = p->image->bytes + (start - p->image->base);
    size_t i = (cur - start) / 2, length = (end - start) / 2;
#ifdef _WIN32
    WCHAR local[128];
    WCHAR *wide = length < 128 ? local : malloc((length + 1) * sizeof *wide);
    if (!wide) return fault(value, start);
    memcpy(wide, text, (length + 1) * sizeof *wide);
    WCHAR *dest = op == PREV_W ? CharPrevW(wide, wide + i) : CharNextW(wide + i);
    i = (size_t)(dest - wide);
    if (wide != local) free(wide);
#else
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    wctype_t marks = locale ? wctype_l("combining", locale) : 0;
    if (op == PREV_W && i) {
        --i;
        while (i && combining(text, i, locale, marks)) --i;
    } else if (op == NEXT_W && i < length) {
        ++i;
        while (i < length && combining(text, i, locale, marks)) ++i;
    }
    if (locale) freelocale(locale);
#endif
    *value = start + (uint32_t)(2 * i);
    return 1;
}

static unsigned find_export(const char *name)
{
    unsigned i = 0;
    while (i < sizeof exports / sizeof exports[0] && strcmp(name, exports[i].name)) ++i;
    return i;
}

int r86_user_supported(const char *name)
{
    return find_export(name) < sizeof exports / sizeof exports[0];
}

int r86_user_dispatch(R86Process *process, const char *name, uint32_t args_va,
                      uint32_t *argc, uint32_t *value)
{
    unsigned op = find_export(name);
    if (op == sizeof exports / sizeof exports[0]) return 0;
    unsigned words = exports[op].words;
    if (*argc < words)
        return fault(value, args_va);
    const uint8_t *args = r86_process_span(process, args_va, words * 4, 0);
    if (!args)
        return fault(value, args_va);
    *argc = words;
    if (op == UPPER || op == LOWER) return char_case(process, pe_u32(args), op == UPPER, value);
    if (op == IS_UPPER) { *value = is_upper(pe_u16(args)); return 1; }
    if (op == PREV_A) return char_previous(process, args, value);
    if (op == UPPER_BUFFER) {
        uint32_t address = pe_u32(args), units = pe_u32(args + 4);
        *value = 0;
        if (!units || !address) return 1;
        if (units > UINT32_MAX / 2) return fault(value, address);
        uint8_t *buffer = r86_process_span(process, address, units * 2, 1);
        if (!buffer) return fault(value, address);
        case_buffer(buffer, units * 2, true);
        *value = units;
        return 1;
    }
    return navigate(process, (UserOp)op, args, value);
}
