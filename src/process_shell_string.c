/* Notepad2 uses these SHLWAPI UTF-16 functions while parsing filenames and switches. */
#include "process_shell_string.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#endif

typedef enum { CMP, CMP_I, CMP_NI, CHR, CHR_I, SUBSTR, SUBSTR_I, COPY_N, TRIM } Op;
static const struct { const char *name; unsigned words; } exports[] = {
    [CMP] = {"StrCmpW", 2}, [CMP_I] = {"StrCmpIW", 2}, [CMP_NI] = {"StrCmpNIW", 3},
    [CHR] = {"StrChrW", 2}, [CHR_I] = {"StrChrIW", 2}, [COPY_N] = {"StrCpyNW", 3},
    [TRIM] = {"StrTrimW", 2}, [SUBSTR] = {"StrStrW", 2}, [SUBSTR_I] = {"StrStrIW", 2}
};
typedef struct {
    const uint8_t *bytes;
    size_t units; /* excludes the terminator, in 16-bit units */
} Text;
typedef struct {
    R86Process *process;
    uint32_t args[3];
    uint32_t *value;
    Op op;
} Call;

static int fault(Call *c, uint32_t va)
{
    *c->value = va;
    return -1;
}

/* The bounded forms accept a nonterminated prefix. Never read the unit after it. */
static int read_text(Call *c, uint32_t va, size_t limit, Text *text)
{
    *text = (Text){0};
    if (!limit) return 1;
    text->bytes = r86_process_span(c->process, va, 2, 0);
    if (!text->bytes) return fault(c, va);
    const R86PeImage *im = c->process->image;
    size_t available = (im->size - (va - im->base)) / 2;
    while (text->units < available && text->units < limit) {
        if (!pe_u16(text->bytes + 2 * text->units)) return 1;
        ++text->units;
    }
    if (text->units == limit) return 1;
    return fault(c, va + (uint32_t)(2 * text->units));
}

#ifdef _WIN32
/* Native APIs receive aligned, terminated host storage only. */
static WCHAR *wide(const Text *s)
{
    WCHAR *copy = calloc(s->units + 1, sizeof *copy);
    if (copy && s->units) memcpy(copy, s->bytes, s->units * 2);
    return copy;
}
#else
/* Portable comparison orders UTF-16 units and folds ASCII switch/extension letters.
 * Windows uses the native shell functions and its configured linguistic collation. */
static uint16_t fold(uint16_t ch, int ignore_case)
{
    return ignore_case && ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
}
#endif

static int compare(Call *c)
{
    size_t limit = c->op == CMP_NI ? c->args[2] : SIZE_MAX;
    if (c->op == CMP_NI && (int32_t)c->args[2] <= 0) return 1;
    Text a, b;
    if (read_text(c, c->args[0], limit, &a) < 0 || read_text(c, c->args[1], limit, &b) < 0)
        return -1;
#ifdef _WIN32
    WCHAR *x = wide(&a), *y = wide(&b);
    int ok = x && y;
    if (ok) {
        int result = c->op == CMP ? StrCmpW(x, y) : c->op == CMP_I ? StrCmpIW(x, y) :
                                                                       StrCmpNIW(x, y, (int)limit);
        *c->value = (uint32_t)result;
    }
    free(y); free(x);
    return ok;
#else
    size_t n = a.units < b.units ? a.units : b.units;
    for (size_t i = 0; i < n; ++i) {
        int x = fold(pe_u16(a.bytes + 2*i), c->op != CMP);
        int y = fold(pe_u16(b.bytes + 2*i), c->op != CMP);
        if (x != y) { *c->value = (uint32_t)(x - y); return 1; }
    }
    *c->value = (a.units > b.units) - (a.units < b.units);
    return 1;
#endif
}

static int find_char(Call *c)
{
    if (!c->args[0]) return 1;
    Text s;
    if (read_text(c, c->args[0], SIZE_MAX, &s) < 0) return -1;
    uint16_t target = (uint16_t)c->args[1];
#ifdef _WIN32
    WCHAR *copy = wide(&s);
    if (!copy) return 0;
    const WCHAR *found = c->op == CHR ? StrChrW(copy, target) : StrChrIW(copy, target);
    if (found) *c->value = c->args[0] + (uint32_t)(2 * (found - copy));
    free(copy);
#else
    if (c->op == CHR && !target) {
        *c->value = c->args[0] + (uint32_t)(2 * s.units);
        return 1;
    }
    for (size_t i = 0; i < s.units; ++i) {
        if (fold(pe_u16(s.bytes + 2*i), c->op == CHR_I) == fold(target, c->op == CHR_I)) {
            *c->value = c->args[0] + (uint32_t)(2*i);
            break;
        }
    }
#endif
    return 1;
}

static int find_string(Call *c)
{
    if (!c->args[0] || !c->args[1]) return 1;
    Text haystack, needle;
    if (read_text(c, c->args[0], SIZE_MAX, &haystack) < 0 ||
        read_text(c, c->args[1], SIZE_MAX, &needle) < 0) return -1;
#ifdef _WIN32
    WCHAR *text = wide(&haystack), *search = wide(&needle);
    if (text && search) {
        const WCHAR *match = c->op == SUBSTR ? StrStrW(text, search) : StrStrIW(text, search);
        if (match) *c->value = c->args[0] + (uint32_t)(2 * (match - text));
    }
    free(search); free(text);
#else
    if (needle.units > haystack.units) return 1;
    int ignore_case = c->op == SUBSTR_I;
    for (size_t i = 0; i <= haystack.units - needle.units; ++i) {
        size_t j = 0;
        while (j < needle.units &&
               fold(pe_u16(haystack.bytes + 2 * (i + j)), ignore_case) ==
               fold(pe_u16(needle.bytes + 2 * j), ignore_case)) ++j;
        if (j == needle.units) {
            *c->value = c->args[0] + (uint32_t)(2 * i);
            break;
        }
    }
#endif
    return 1;
}

static int copy_n(Call *c)
{
    uint32_t capacity = c->args[2];
    *c->value = c->args[0];
    if ((int32_t)capacity <= 0) return 1;
    Text s = {0};
    if (c->args[1] && read_text(c, c->args[1], capacity - 1, &s) < 0) return -1;
    uint8_t *dest = r86_process_span(c->process, c->args[0], s.units * 2 + 2, 1);
    if (!dest) return fault(c, c->args[0]);
    if (s.units) memmove(dest, s.bytes, s.units * 2);
    dest[s.units * 2] = dest[s.units * 2 + 1] = 0;
    return 1;
}

static int has(const uint8_t *bits, const uint8_t *word)
{
    uint16_t ch = pe_u16(word);
    return (bits[ch / 8] & (1u << (ch % 8))) != 0;
}

static int trim(Call *c)
{
    Text s, set;
    if (read_text(c, c->args[0], SIZE_MAX, &s) < 0 ||
        read_text(c, c->args[1], SIZE_MAX, &set) < 0) return -1;
    if (!s.units || !set.units) return 1;
    uint8_t members[65536 / 8] = {0};
    for (size_t i = 0; i < set.units; ++i) {
        uint16_t ch = pe_u16(set.bytes + 2*i);
        members[ch / 8] |= (uint8_t)(1u << (ch % 8));
    }
    size_t begin = 0, end = s.units;
    while (begin < end && has(members, s.bytes + 2*begin)) ++begin;
    while (end > begin && has(members, s.bytes + 2*(end-1))) --end;
    if (!begin && end == s.units) return 1;
    size_t bytes = (end - begin) * 2;
    uint8_t *dest = r86_process_span(c->process, c->args[0], bytes + 2, 1);
    if (!dest) return fault(c, c->args[0]);
    memmove(dest, s.bytes + 2*begin, bytes);
    dest[bytes] = dest[bytes + 1] = 0;
    *c->value = 1;
    return 1;
}

static int operation(const char *name)
{
    for (unsigned i = 0; i < sizeof exports / sizeof exports[0]; ++i)
        if (!strcmp(name, exports[i].name)) return (int)i;
    return -1;
}

int r86_shell_string_supported(const char *name) { return operation(name) >= 0; }

int r86_shell_string_dispatch(R86Process *process, const char *name, uint32_t args_va,
                              uint32_t *argc, uint32_t *value)
{
    int op = operation(name);
    if (op < 0) return 0;
    Call c = {.process = process, .value = value, .op = (Op)op};
    unsigned n = exports[op].words;
    const uint8_t *args = r86_process_span(process, args_va, 4*n, 0);
    if (!args || *argc < n) return fault(&c, args_va);
    for (unsigned i = 0; i < n; ++i) c.args[i] = pe_u32(args + 4*i);
    *argc = n; /* Win32 stdcall */
    *value = 0;
    if (op == TRIM) return trim(&c);
    if (op == COPY_N) return copy_n(&c);
    if (op == CHR || op == CHR_I) return find_char(&c);
    if (op == SUBSTR || op == SUBSTR_I) return find_string(&c);
    return compare(&c);
}
