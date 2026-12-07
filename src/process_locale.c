/* Notepad2's code-page checks and Scintilla's input-language query use these
 * Win86emu kernel32/user32/gdi32 stdcall signatures. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "process_locale.h"
#include "pe_bytes.h"
#include "platform_internal.h"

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

typedef enum { CP_INFO, CP_VALID, LEAD_BYTE, INFO_A, INFO_W, KEYBOARD, CHARSET, STRING_TYPE } LocaleOp;
static const struct { const char *dll, *name; LocaleOp op; unsigned n; } exports[] = {
    {"KERNEL32.dll", "GetCPInfo", CP_INFO, 2}, {"KERNEL32.dll", "IsValidCodePage", CP_VALID, 1},
    {"KERNEL32.dll", "IsDBCSLeadByteEx", LEAD_BYTE, 2},
    {"KERNEL32.dll", "GetLocaleInfoA", INFO_A, 4}, {"KERNEL32.dll", "GetLocaleInfoW", INFO_W, 4},
    {"KERNEL32.dll", "GetStringTypeW", STRING_TYPE, 4},
    {"USER32.dll", "GetKeyboardLayout", KEYBOARD, 1},
    {"GDI32.dll", "TranslateCharsetInfo", CHARSET, 3}
};

typedef struct {
    R86PlatformBridge *b;
    uint32_t a[4], *value;
} LocaleCall;
enum { NUM_EXPORTS = sizeof exports / sizeof exports[0] };

static unsigned lookup(const R86ProcessImport *s)
{
    for (unsigned i = 0; i < NUM_EXPORTS; ++i)
        if (!strcmp(s->name, exports[i].name) && r86_same_dll(s->dll, exports[i].dll)) return i;
    return NUM_EXPORTS;
}

int r86_locale_supported(const R86ProcessImport *symbol)
{
    return lookup(symbol) != NUM_EXPORTS;
}

static int fail(LocaleCall *c, uint32_t error)
{
    c->b->last_error = error;
    *c->value = 0;
    return 1;
}

static int copy_out(LocaleCall *c, uint32_t va, const void *src, size_t n)
{
    uint8_t *out = r86_process_span(c->b->process, va, n, 1);
    if (!out) { *c->value = va; return -1; }
    memcpy(out, src, n);
    return 1;
}

#ifndef _WIN32
/* Match the encoding set supported by process_codepage.c on the headless
 * host. The Windows backend always uses the device's installed NLS tables. */
static bool portable_page(uint32_t page)
{
    return page == 1252 || page == 437 || page == 65001;
}
#endif

static int cp_info(LocaleCall *c)
{
    uint32_t cp = c->a[0];
    uint8_t data[20] = {0}; /* CPINFO on x86: MaxCharSize, DefaultChar[2], LeadByte[12]. */
    if (!c->a[1]) return fail(c, 87);
#ifdef _WIN32
    CPINFO info;
    if (!GetCPInfo(cp, &info)) return fail(c, GetLastError());
    r86_put_u32(data, info.MaxCharSize);
    memcpy(data + 4, info.DefaultChar, 2);
    memcpy(data + 6, info.LeadByte, 12);
#else
    if (!portable_page(cp) && cp != 0 && cp != 1) return fail(c, 87);
    r86_put_u32(data, cp == 65001 ? 4 : 1);
    data[4] = '?';
#endif
    *c->value = 1;
    return copy_out(c, c->a[1], data, sizeof data);
}

static int charset_info(LocaleCall *c)
{
    enum { FROM_CHARSET = 1, FROM_PAGE, FROM_SIGNATURE, FROM_LOCALE = 0x1000 };
    uint32_t source = c->a[0], dst = c->a[1], kind = c->a[2];
    uint32_t bits[2] = {0};
    if (!dst) return fail(c, 87);
    if (kind == FROM_SIGNATURE) {
        if (!source) return fail(c, 87);
        const uint8_t *p = r86_process_span(c->b->process, source, 8, 0);
        if (!p) { *c->value = source; return -1; }
        bits[0] = pe_u32(p);
        bits[1] = pe_u32(p + 4);
    } else if (kind != FROM_CHARSET && kind != FROM_PAGE && kind != FROM_LOCALE) return fail(c, 87);
#ifdef _WIN32
    CHARSETINFO ci = {0};
    _Static_assert(sizeof ci == 32, "CHARSETINFO contains eight 32-bit fields");
    DWORD signature[] = {bits[0], bits[1]};
    DWORD *input = kind == FROM_SIGNATURE ? signature : (DWORD *)(uintptr_t)source;
    SetLastError(c->b->last_error);
    if (!TranslateCharsetInfo(input, &ci, kind)) return fail(c, GetLastError());
    *c->value = 1;
    return copy_out(c, dst, &ci, sizeof ci);
#else
    /* The headless locale models ANSI_CHARSET and its Latin-1 fsCsb bit. */
    bool latin = (kind == FROM_CHARSET && source == 0) || (kind == FROM_PAGE && source == 1252) ||
                 (kind == FROM_SIGNATURE && bits[0] == 1 && bits[1] == 0);
    if (!latin) return fail(c, 87);
    uint8_t ci[32] = {0};
    r86_put_u32(ci + 4, 1252);
    r86_put_u32(ci + 24, 1);
    *c->value = 1;
    return copy_out(c, dst, ci, sizeof ci);
#endif
}

#ifdef _WIN32
static int locale_info(LocaleCall *c, bool wide)
{
    uint32_t lcid = c->a[0], flags = c->a[1], va = c->a[2], capacity = c->a[3];
    if (capacity > INT_MAX || (capacity && !va)) return fail(c, 87);
    int n = wide ? GetLocaleInfoW(lcid, flags, NULL, 0) : GetLocaleInfoA(lcid, flags, NULL, 0);
    if (!n) return fail(c, GetLastError());
    *c->value = (uint32_t)n;
    if (!capacity) return 1;
    if (capacity < (unsigned)n) return fail(c, 122);
    size_t width = wide ? 2 : 1;
    void *buffer = malloc((size_t)n * width);
    if (!buffer) return fail(c, 8);
    n = wide ? GetLocaleInfoW(lcid, flags, buffer, n) : GetLocaleInfoA(lcid, flags, buffer, n);
    int status;
    if (n) {
        *c->value = (uint32_t)n;
        status = copy_out(c, va, buffer, (size_t)n * width);
    } else status = fail(c, GetLastError());
    free(buffer);
    return status;
}
#else
static int locale_info(LocaleCall *c, bool wide)
{
    uint32_t lcid = c->a[0], flags = c->a[1], capacity = c->a[3];
    if (lcid != 0x0409 && lcid != 0x0400 && lcid != 0x0800 && lcid != 0) return fail(c, 87);
    if (capacity > INT_MAX || (capacity && !c->a[2])) return fail(c, 87);
    uint32_t kind = flags & UINT32_C(0x1fffffff);
    bool number = (flags & UINT32_C(0x20000000)) != 0;
    const char *text;
    if (kind == 0x1004) text = "1252";  /* LOCALE_IDEFAULTANSICODEPAGE */
    else if (kind == 0x0d) text = "1";   /* LOCALE_IMEASURE: US customary */
    else if (kind == 0x0f && !number) text = ","; /* LOCALE_STHOUSAND */
    else return fail(c, 1004);
    uint32_t n = number ? (wide ? 2u : 4u) : (uint32_t)strlen(text) + 1;
    *c->value = n;
    if (!capacity) return 1;
    if (capacity < n) return fail(c, 122);
    uint8_t data[10] = {0};
    if (number) r86_put_u32(data, kind == 0x1004 ? 1252 : 1);
    else for (uint32_t i = 0; i < n; ++i) data[i * (wide ? 2 : 1)] = (uint8_t)text[i];
    return copy_out(c, c->a[2], data, n * (wide ? 2u : 1u));
}
#endif

static int scalar(LocaleCall *c, LocaleOp op)
{
    uint32_t arg = c->a[0];
    if (op == KEYBOARD) {
        /* The guest can query its own thread. HKL's low word is the language
         * ID, and its high word identifies the layout. */
        if (arg && arg != r86_platform_current_id(true)) return fail(c, 1444);
#ifdef _WIN32
        *c->value = (uint32_t)(uintptr_t)GetKeyboardLayout(0);
#else
        *c->value = UINT32_C(0x04090409);
#endif
    } else if (op == CP_VALID) {
#ifdef _WIN32
        *c->value = IsValidCodePage(arg) != FALSE;
#else
        *c->value = portable_page(arg);
#endif
    } else {
#ifdef _WIN32
        *c->value = IsDBCSLeadByteEx(arg, (BYTE)c->a[1]) != FALSE;
#else
        if (!portable_page(arg) && arg != 0 && arg != 1) return fail(c, 87);
        *c->value = 0;
#endif
    }
    return 1;
}

#ifndef _WIN32
static uint16_t portable_type(uint16_t ch, locale_t locale)
{
    uint16_t flags = (iswupper_l(ch, locale) ? 1 : 0) | (iswlower_l(ch, locale) ? 2 : 0) |
        (iswdigit_l(ch, locale) ? 4 : 0) | (iswspace_l(ch, locale) ? 8 : 0) |
        (iswpunct_l(ch, locale) ? 0x10 : 0) | (iswcntrl_l(ch, locale) ? 0x20 : 0) |
        (iswblank_l(ch, locale) ? 0x40 : 0) | (iswxdigit_l(ch, locale) ? 0x80 : 0) |
        (iswalpha_l(ch, locale) ? 0x100 : 0);
    return (uint16_t)(flags | (flags || iswprint_l(ch, locale) ? 0x200 : 0));
}
#endif

static uint32_t classify(uint32_t type, const uint8_t *source, unsigned units, uint16_t *result)
{
#ifdef _WIN32
    size_t bytes = (size_t)units * sizeof(WCHAR);
    WCHAR *aligned = malloc(bytes);
    if (!aligned) return 8;
    memcpy(aligned, source, bytes);
    uint32_t error = GetStringTypeW(type, aligned, (int)units, result) ? 0 : GetLastError();
    free(aligned);
    return error;
#else
    /* Linux supplies CTYPE1 character classes. Windows provides its own
     * data for bidirectional layout and script-specific classifications. */
    if (type != 1) return 120;
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!locale) return 120;
    for (unsigned i = 0; i < units; ++i) result[i] = portable_type(pe_u16(source + 2u * i), locale);
    freelocale(locale);
    return 0;
#endif
}

static unsigned terminated_units(const R86Process *p, uint32_t va, const uint8_t *source)
{
    size_t units = (p->image->size - (va - p->image->base)) / 2;
    for (unsigned i = 0; i < units && i < INT_MAX; ++i)
        if (!pe_u16(source + 2u * i)) return i + 1;
    return 0;
}

static int string_type(LocaleCall *c)
{
    uint32_t type = c->a[0], src = c->a[1], dst = c->a[3];
    int32_t count = (int32_t)c->a[2];
    if (type != 1 && type != 2 && type != 4) return fail(c, 1004);
    if (!src || !dst || src == dst || !count) return fail(c, 87);
    R86Process *p = c->b->process;
    const uint8_t *in = r86_process_span(p, src, count < 0 ? 2 : (size_t)count * 2, 0);
    if (!in) { *c->value = src; return -1; }
    unsigned units = count < 0 ? terminated_units(p, src, in) : (unsigned)count;
    if (!units) { *c->value = src; return -1; }
    size_t bytes = (size_t)units * 2;
    uint8_t *out = r86_process_span(p, dst, bytes, 1);
    if (!out) { *c->value = dst; return -1; }
    uint16_t *result = malloc(bytes);
    if (!result) return fail(c, 8);
    uint32_t error = classify(type, in, units, result);
    if (!error) memcpy(out, result, bytes);
    free(result);
    if (error) return fail(c, error);
    *c->value = 1;
    return 1;
}

int r86_locale_dispatch(R86PlatformBridge *b, const R86ProcessImport *symbol,
                        uint32_t args_va, uint32_t *argc, uint32_t *value)
{
    unsigned i = lookup(symbol);
    if (i == NUM_EXPORTS) return 0;
    unsigned n = exports[i].n;
    const uint8_t *args = r86_process_span(b->process, args_va, n * 4, 0);
    if (!args || *argc < n) { *value = args_va; return -1; }
    LocaleCall c = {.b = b, .value = value};
    for (unsigned j = 0; j < n; ++j) c.a[j] = pe_u32(args + j * 4);
    *argc = n;
    LocaleOp op = exports[i].op;
    if (op == CP_INFO) return cp_info(&c);
    if (op == STRING_TYPE) return string_type(&c);
    if (op == CHARSET) return charset_info(&c);
    if (op == INFO_A || op == INFO_W) return locale_info(&c, op == INFO_W);
    return scalar(&c, op);
}
