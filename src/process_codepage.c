/* Windows NLS uses guest UTF-16 units on both supported host architectures. */
#include "process_lookup.h"
#include "pe_bytes.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <iconv.h>
#endif

enum { NO_MEMORY = 8, BAD_PARAMETER = 87, TOO_SMALL = 122, BAD_FLAGS = 1004, NO_TRANSLATION = 1113 };
typedef struct {
    int to_wide, used_default, report_default;
    uint32_t page, flags, error;
    const uint8_t *source, *replacement;
    size_t bytes;
} Conversion;

uint32_t r86_codepage_ansi(void)
{
#ifdef _WIN32
    return GetACP();
#else
    return 1252;
#endif
}

uint32_t r86_codepage_oem(void)
{
#ifdef _WIN32
    return GetOEMCP();
#else
    return 437;
#endif
}

static int failed(R86LookupCall *call, uint32_t error)
{
    call->bridge->last_error = error;
    *call->value = 0;
    return 1;
}

static int fault(R86LookupCall *call, uint32_t address)
{
    *call->value = address;
    return -1;
}

static int source_size(R86LookupCall *call, Conversion *c)
{
    uint32_t n = call->a[3], va = call->a[2];
    size_t width = c->to_wide ? 1 : 2;
    c->source = r86_process_span(call->bridge->process, va, width, 0);
    if (!c->source) return fault(call, va);
    if (n != UINT32_MAX) {
        c->bytes = (size_t)n * width;
        if (!r86_process_span(call->bridge->process, va, c->bytes, 0)) return fault(call, va);
        return 1;
    }
    const R86PeImage *image = call->bridge->image;
    size_t available = image->size - (va - image->base);
    for (size_t i = 0; i + width <= available; i += width) {
        unsigned unit = width == 1 ? c->source[i] : pe_u16(c->source + i);
        if (!unit) { c->bytes = i + width; return 1; }
    }
    return fault(call, va + (uint32_t)(available - available % width));
}

#ifdef _WIN32
static size_t convert(Conversion *c, uint8_t *out, size_t capacity)
{
    int rc = 0;
    BOOL used = FALSE;
    if (c->to_wide) {
        rc = MultiByteToWideChar(c->page, c->flags, (const char *)c->source, (int)c->bytes,
                                 (WCHAR *)out, (int)(capacity / 2));
    } else {
        /* Guest UTF-16 pointers can be unaligned; ARM requires aligned WCHARs. */
        WCHAR *wide = malloc(c->bytes);
        if (!wide) { c->error = NO_MEMORY; return 0; }
        memcpy(wide, c->source, c->bytes);
        rc = WideCharToMultiByte(c->page, c->flags, wide, (int)(c->bytes / 2),
                                 (char *)out, (int)capacity, (const char *)c->replacement,
                                 c->report_default ? &used : NULL);
        if (!rc) c->error = GetLastError();
        free(wide);
    }
    if (!rc && !c->error) c->error = GetLastError();
    c->used_default = used != FALSE;
    return (size_t)rc * (c->to_wide ? 2 : 1);
}
#else
static const char *encoding(uint32_t page)
{
    switch (page) {
    case 0: case 1252: return "WINDOWS-1252";
    case 1: case 437: return "CP437";
    case 65001: return "UTF-8";
    default: return NULL;
    }
}

/* Consume the valid prefix of an ill-formed UTF-8 sequence as one replacement. */
static size_t invalid_prefix(const uint8_t *s, size_t left)
{
    unsigned n = *s >= 0xf0 && *s <= 0xf4 ? 4 : *s >= 0xe0 && *s <= 0xef ? 3 :
                 *s >= 0xc2 && *s <= 0xdf ? 2 : 1;
    if (left > 1 && ((*s == 0xe0 && s[1] < 0xa0) || (*s == 0xed && s[1] >= 0xa0) ||
        (*s == 0xf0 && s[1] < 0x90) || (*s == 0xf4 && s[1] >= 0x90))) return 1;
    size_t i = 1;
    while (i < left && i < n && (s[i] & 0xc0) == 0x80) ++i;
    return i;
}

static size_t replacement(Conversion *c, const uint8_t *src, size_t left, uint8_t repl[4], size_t *skip)
{
    if (c->to_wide) {
        *skip = c->page == 65001 ? invalid_prefix(src, left) : 1;
        repl[0] = 0xfd; repl[1] = 0xff;
        return 2;
    }
    uint16_t unit = pe_u16(src);
    *skip = left >= 4 && unit >= 0xd800 && unit <= 0xdbff && pe_u16(src+2) >= 0xdc00 &&
            pe_u16(src+2) <= 0xdfff ? 4 : 2;
    if (c->page == 65001) {
        repl[0] = 0xef; repl[1] = 0xbf; repl[2] = 0xbd;
        return 3;
    }
    repl[0] = c->replacement ? *c->replacement : '?';
    c->used_default = 1;
    return 1;
}

static size_t convert(Conversion *c, uint8_t *out, size_t capacity)
{
    const char *name = encoding(c->page);
    if (!name) { c->error = BAD_PARAMETER; return 0; }
    uint32_t allowed = c->page == 65001 ? (c->to_wide ? 8 : 0x80) : (c->to_wide ? 9 : 0x400);
    if (c->flags & ~allowed) { c->error = BAD_FLAGS; return 0; }
    iconv_t cd = iconv_open(c->to_wide ? "UTF-16LE" : name, c->to_wide ? name : "UTF-16LE");
    if (cd == (iconv_t)-1) { c->error = BAD_PARAMETER; return 0; }
    char *in = (char *)c->source;
    size_t left = c->bytes, total = 0;
    while (left) {
        char scratch[512];
        size_t room = out ? capacity - total : sizeof scratch, remaining = room;
        char *next = out ? (char *)out + total : scratch;
        size_t result = iconv(cd, &in, &left, &next, &remaining);
        total += room - remaining;
        if (result != (size_t)-1) continue;
        if (errno == E2BIG && !out) continue;
        if (errno == E2BIG) { c->error = TOO_SMALL; break; }
        if ((errno != EILSEQ && errno != EINVAL) || (c->flags & (8 | 0x80))) {
            c->error = NO_TRANSLATION; break;
        }
        uint8_t repl[4]; size_t skip;
        size_t n = replacement(c, (uint8_t *)in, left, repl, &skip);
        if (out && n > capacity - total) { c->error = TOO_SMALL; break; }
        if (out) memcpy(out + total, repl, n);
        total += n; in += skip; left -= skip;
    }
    iconv_close(cd);
    return c->error ? 0 : total;
}
#endif

int r86_process_ansi_lead_byte(unsigned byte)
{
#ifdef _WIN32
    return IsDBCSLeadByteEx(CP_ACP, (BYTE)byte) != FALSE;
#else
    (void)byte;
    return 0; /* The portable ANSI code page here is Windows-1252 (SBCS). */
#endif
}

static uint32_t ansi_from_wide(R86Process *p, uint32_t va)
{
    const uint8_t *wide = r86_process_span(p, va, 2, 0);
    if (!wide) return 0;
    size_t available = p->image->size - (va - p->image->base);
    size_t bytes = 0;
    do {
        if (available - bytes < 2) return 0;
        bytes += 2;
    } while (pe_u16(wide + bytes - 2));
    Conversion c = {.source = wide, .bytes = bytes}; /* CP_ACP, UTF-16LE to narrow */
    size_t length = convert(&c, NULL, 0);
    if (!length || length > INT_MAX) return 0;
    uint32_t dest = r86_process_alloc(p, (uint32_t)length);
    uint8_t *out = r86_process_span(p, dest, length, 1);
    if (out && convert(&c, out, length) == length) return dest;
    r86_process_free(p, dest);
    return 0;
}

uint32_t r86_process_ansi_command_line(R86Process *p)
{
    if (!p->command_line_a) p->command_line_a = ansi_from_wide(p, p->command_line_w);
    return p->command_line_a;
}

uint32_t r86_process_ansi_module_name(R86Process *p)
{
    if (!p->module_name_a) p->module_name_a = ansi_from_wide(p, p->module_name_w);
    return p->module_name_a;
}

static int convert_result(R86LookupCall *call, Conversion *c, uint8_t *used)
{
    size_t bytes = convert(c, NULL, 0);
    if (!bytes) return failed(call, c->error);
    unsigned width = c->to_wide ? 2 : 1;
    size_t count = bytes / width;
    if (call->a[5]) {
        if (count > call->a[5]) return failed(call, TOO_SMALL);
        uint32_t va = call->a[4];
        uint8_t *dest = r86_process_span(call->bridge->process, va, bytes, 1);
        if (!dest) return fault(call, va);
        if (dest < c->source + c->bytes && c->source < dest + bytes) return failed(call, BAD_PARAMETER);
        uint8_t *temp = malloc(bytes); /* aligned WCHAR output on ARM, atomic guest writes */
        if (!temp) return failed(call, NO_MEMORY);
        size_t actual = convert(c, temp, bytes);
        if (actual == bytes) memcpy(dest, temp, bytes);
        free(temp);
        if (actual != bytes) return failed(call, c->error);
    }
    if (used) r86_put_u32(used, c->used_default);
    *call->value = (uint32_t)count;
    return 1;
}

int r86_codepage_convert(R86LookupCall *call, int to_wide)
{
    Conversion c = {.to_wide = to_wide, .page = call->a[0], .flags = call->a[1]};
    if (!call->a[2] || !call->a[3] || (call->a[3] > INT_MAX && call->a[3] != UINT32_MAX) ||
        call->a[5] > INT_MAX || (call->a[5] && !call->a[4])) return failed(call, BAD_PARAMETER);
    int rc = source_size(call, &c);
    if (rc < 0) return rc;
    uint8_t *used = NULL;
    if (!to_wide) {
        if ((c.page == 65001 || c.page == 65000 || c.page == 54936) && (call->a[6] || call->a[7]))
            return failed(call, BAD_PARAMETER);
        if (call->a[6]) {
            c.replacement = r86_process_span(call->bridge->process, call->a[6], 1, 0);
            if (!c.replacement) return fault(call, call->a[6]);
#ifdef _WIN32
            if (IsDBCSLeadByteEx(c.page, *c.replacement) &&
                !r86_process_span(call->bridge->process, call->a[6], 2, 0)) return fault(call, call->a[6]);
#endif
        }
        if (call->a[7]) {
            c.report_default = 1;
            used = r86_process_span(call->bridge->process, call->a[7], 4, 1);
            if (!used) return fault(call, call->a[7]);
        }
    }
    return convert_result(call, &c, used);
}
