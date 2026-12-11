/* x86 wsprintf and sprintf varargs are guest DWORDs. wvsprintfW takes a guest
 * va_list explicitly. Decode these here without forwarding host varargs. */
#include "process_format.h"
#include "pe_bytes.h"

#include <string.h>

enum { LIMIT = 1024 };
typedef struct {
    R86Process *process;
    uint32_t cursor, remaining, fault;
    unsigned unit, used;
    uint16_t out[LIMIT];
} Format;

typedef struct {
    unsigned width, precision, has_precision, left, zero, alternate;
    uint16_t length, type;
} Spec;

int r86_format_supported(const char *name)
{
    return !strcmp(name, "wsprintfW") || !strcmp(name, "wsprintfA") || !strcmp(name, "wvsprintfW") ||
           !strcmp(name, "sprintf");
}

static int read_text(Format *f, uint32_t va, uint16_t *out, unsigned limit, unsigned *count)
{
    for (*count = 0; *count < limit; ++*count) {
        uint64_t at = (uint64_t)va + (uint64_t)*count * f->unit;
        const uint8_t *p = at <= UINT32_MAX ? r86_process_span(f->process, (uint32_t)at, f->unit, 0) : NULL;
        if (!p) { f->fault = (uint32_t)at; return -1; }
        unsigned c = f->unit == 2 ? pe_u16(p) : *p;
        if (!c) break;
        out[*count] = (uint16_t)c;
    }
    return 1;
}

static unsigned decimal(const uint16_t **cursor)
{
    unsigned n = 0;
    while (**cursor >= '0' && **cursor <= '9') {
        if (n < LIMIT) n = 10 * n + (unsigned)(**cursor - '0');
        ++*cursor;
    }
    return n;
}

static Spec specifier(const uint16_t **cursor)
{
    Spec s = {0};
    for (;;) {
        if (**cursor == '-') s.left = 1;
        else if (**cursor == '0') s.zero = 1;
        else if (**cursor == '#') s.alternate = 1;
        else break;
        ++*cursor;
    }
    s.width = decimal(cursor);
    if (**cursor == '.') {
        ++*cursor;
        s.has_precision = 1;
        s.precision = decimal(cursor);
    }
    if (**cursor == 'l' || **cursor == 'h' || **cursor == 'w') s.length = *(*cursor)++;
    s.type = **cursor;
    if (s.type) ++*cursor;
    return s;
}

static int repeat(Format *f, uint16_t c, unsigned n)
{
    if (n >= LIMIT - f->used) return 0;
    for (unsigned i = 0; i < n; ++i) f->out[f->used++] = c;
    return 1;
}

static int string_field(Format *f, const Spec *s, uint32_t arg)
{
    if ((s->length == 'h' && f->unit == 2) ||
        ((s->length == 'l' || s->length == 'w') && f->unit == 1)) return 0;
    uint16_t text[LIMIT];
    unsigned n = 1;
    if (s->type == 'c') text[0] = (uint16_t)arg;
    else {
        unsigned limit = s->has_precision && s->precision < LIMIT ? s->precision : LIMIT;
        if (!arg) return 0;
        int rc = read_text(f, arg, text, limit, &n);
        if (rc != 1) return rc;
    }
    unsigned pad = s->width > n ? s->width - n : 0;
    if (!s->left && !repeat(f, ' ', pad)) return 0;
    if (n >= LIMIT - f->used) return 0;
    memcpy(f->out + f->used, text, n * sizeof *text);
    f->used += n;
    return !s->left || repeat(f, ' ', pad);
}

static int number_field(Format *f, const Spec *s, uint32_t n)
{
    unsigned hex = s->type == 'x' || s->type == 'X', base = hex ? 16 : 10;
    unsigned sign = (s->type == 'd' || s->type == 'i') && (n >> 31);
    if (s->length && s->length != 'l') return 0;
    if (sign) n = 0u - n;
    unsigned prefix = hex && s->alternate ? 2u : sign;
    uint16_t digits[10];
    unsigned count = 0;
    uint16_t alpha = s->type == 'X' ? 'A' : 'a';
    do {
        unsigned d = n % base;
        digits[count++] = (uint16_t)(d < 10 ? '0' + d : alpha + d - 10);
        n /= base;
    } while (n);
    unsigned zeros = s->precision > count ? s->precision - count : 0;
    unsigned size = prefix + zeros + count;
    unsigned pad = s->width > size ? s->width - size : 0;
    if (!s->left && s->zero) { zeros += pad; pad = 0; }
    if (!s->left && !repeat(f, ' ', pad)) return 0;
    if (sign && !repeat(f, '-', 1)) return 0;
    if (prefix == 2 && (!repeat(f, '0', 1) || !repeat(f, s->type, 1))) return 0;
    if (!repeat(f, '0', zeros) || count >= LIMIT - f->used) return 0;
    while (count) f->out[f->used++] = digits[--count];
    return !s->left || repeat(f, ' ', pad);
}

static int render(Format *f, const uint16_t *cursor)
{
    while (*cursor) {
        uint16_t c = *cursor++;
        if (c != '%' || *cursor == '%') {
            if (c == '%') ++cursor;
            if (!repeat(f, c, 1)) return 0;
            continue;
        }
        Spec s = specifier(&cursor);
        if (!s.type || s.width >= LIMIT || s.precision >= LIMIT) return 0;
        const uint8_t *word = r86_process_span(f->process, f->cursor, 4, 0);
        if (!word || !f->remaining) { f->fault = f->cursor; return -1; }
        --f->remaining;
        f->cursor += 4;
        uint32_t arg = pe_u32(word);
        int rc;
        switch (s.type) {
        case 'c': case 's': rc = string_field(f, &s, arg); break;
        case 'd': case 'i': case 'u': case 'x': case 'X': rc = number_field(f, &s, arg); break;
        default: return 0;
        }
        if (rc != 1) return rc;
    }
    return 1;
}

int r86_format_dispatch(R86Process *process, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    if (!r86_format_supported(name)) return 0;
    int listed = !strcmp(name, "wvsprintfW");
    unsigned fixed = listed ? 3 : 2;
    const uint8_t *args = r86_process_span(process, args_va, fixed * 4, 0);
    if (!args || *argc < fixed) { *value = args_va; return -1; }
    int narrow = !strcmp(name, "wsprintfA") || !strcmp(name, "sprintf");
    Format f = {.process = process, .unit = narrow ? 1u : 2u,
                .cursor = listed ? pe_u32(args + 8) : args_va + 8,
                .remaining = listed ? UINT32_MAX : *argc - 2};
    *argc = listed ? 3 : 0;
    unsigned n;
    uint16_t format[LIMIT];
    int rc = read_text(&f, pe_u32(args + 4), format, LIMIT, &n);
    if (rc > 0) {
        if (n == LIMIT) return 0;
        format[n] = 0;
        rc = render(&f, format);
    }
    if (rc < 0) { *value = f.fault; return -1; }
    if (!rc) return 0;
    uint32_t va = pe_u32(args);
    uint8_t *out = r86_process_span(process, va, (f.used + 1) * f.unit, 1);
    if (!out) { *value = va; return -1; }
    f.out[f.used] = 0;
    for (unsigned i = 0; i <= f.used; ++i) {
        *out++ = (uint8_t)f.out[i];
        if (f.unit == 2) *out++ = (uint8_t)(f.out[i] >> 8);
    }
    *value = f.used;
    return 1;
}
