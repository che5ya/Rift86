/* The Notepad2 paths use integer scanf conversions. Keep the input and
 * varargs in guest memory and preserve the i386 cdecl caller cleanup. */
#include "crt_internal.h"

#include <stdbool.h>

typedef struct {
    const uint8_t *data;
    size_t at, size, unit;
} Cursor;

static unsigned peek(const Cursor *c)
{
    if (c->at >= c->size) return 0;
    const uint8_t *unit = c->data + c->at * c->unit;
    return c->unit == 2 ? pe_u16(unit) : *unit;
}

static unsigned consume(Cursor *c)
{
    unsigned ch = peek(c);
    if (ch) ++c->at;
    return ch;
}

static bool space(unsigned ch)
{
    return ch == ' ' || (ch >= '\t' && ch <= '\r');
}

static void whitespace(Cursor *c)
{
    while (space(peek(c))) ++c->at;
}

static unsigned digit(unsigned ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    ch |= 32;
    return ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : 16;
}

static int number(Cursor *input, unsigned base, size_t width, uint32_t *value)
{
    whitespace(input);
    if (!peek(input)) return -1; /* Input failure. */
    size_t end = input->size - input->at;
    if (width < end) end = width;
    size_t limit = input->at + end;
    bool negative = peek(input) == '-';
    if (negative || peek(input) == '+') consume(input);
    if (input->at == limit) return 0;
    if ((base == 0 || base == 16) && peek(input) == '0') {
        Cursor after = *input;
        consume(&after);
        if (after.at < limit && (peek(&after) | 32) == 'x') {
            consume(&after);
            *input = after;
            base = 16;
        } else if (!base) base = 8;
    }
    if (!base) base = 10;
    uint32_t result = 0;
    size_t begin = input->at;
    while (input->at < limit) {
        unsigned d = digit(peek(input));
        if (d >= base) break;
        /* Keep the low DWORD, matching a 32-bit destination. */
        result = result * base + d;
        ++input->at;
    }
    if (begin == input->at) return 0;
    *value = negative ? 0u - result : result;
    return 1;
}

static unsigned conversion_base(unsigned c)
{
    switch (c) {
    case 'i': return 0;
    case 'o': return 8;
    case 'd': case 'u': return 10;
    case 'x': case 'X': return 16;
    default: return 1;
    }
}

typedef struct {
    R86CrtCall *call;
    Cursor src, fmt;
    uint32_t frame, words, used, matches;
} Scan;

static int convert(Scan *scan)
{
    bool suppress = peek(&scan->fmt) == '*';
    if (suppress) consume(&scan->fmt);
    size_t width = 0;
    while (digit(peek(&scan->fmt)) < 10 && width < UINT32_MAX / 10)
        width = width * 10 + digit(consume(&scan->fmt));
    unsigned base = conversion_base(consume(&scan->fmt));
    if (base == 1) return 0;
    uint32_t n;
    int result = number(&scan->src, base, width ? width : SIZE_MAX, &n);
    if (result < 0 && !scan->matches) *scan->call->value = UINT32_MAX;
    if (result <= 0) return 2;
    if (suppress) return 1;
    uint32_t va = scan->frame + scan->used * 4;
    const uint8_t *arg = r86_process_span(scan->call->bridge->process, va, 4, 0);
    if (!arg || scan->used >= scan->words) return r86_crt_fault(scan->call, va);
    uint32_t address = pe_u32(arg);
    uint8_t *out = r86_process_span(scan->call->bridge->process, address, 4, 1);
    if (!out) return r86_crt_fault(scan->call, address);
    r86_put_u32(out, n);
    ++scan->used;
    *scan->call->value = ++scan->matches;
    return 1;
}

int r86_crt_scan(R86CrtBridge *bridge, unsigned unit, uint32_t va, uint32_t *argc, uint32_t *value)
{
    R86CrtCall call = {.bridge = bridge, .value = value};
    const uint8_t *frame = r86_process_span(bridge->process, va, 8, 0);
    if (*argc < 2 || !frame) return r86_crt_fault(&call, va);
    size_t length, format;
    const uint8_t *text = r86_crt_text(&call, pe_u32(frame), unit, &length);
    if (!text) return -1;
    const uint8_t *fmt = r86_crt_text(&call, pe_u32(frame + 4), unit, &format);
    if (!fmt) return -1;
    Scan scan = {&call, {text, 0, length / unit, unit}, {fmt, 0, format / unit, unit}, va, *argc, 2, 0};
    *argc = 0;
    *value = 0;
    unsigned ch;
    while ((ch = consume(&scan.fmt))) {
        if (space(ch)) whitespace(&scan.src);
        else if (ch == '%' && peek(&scan.fmt) != '%') {
            int result = convert(&scan);
            if (result != 1) return result == 2 ? 1 : result;
        } else {
            if (ch == '%') consume(&scan.fmt);
            unsigned input = consume(&scan.src);
            if (!input && !scan.matches) *value = UINT32_MAX;
            if (input != ch) break;
        }
    }
    return 1;
}
