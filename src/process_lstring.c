/* KERNEL32 legacy string APIs in the Notepad2 4.2.25 import table. */
#include "process_lstring.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

typedef enum { LENGTH, COPY, COPY_N, CONCAT, COMPARE, COMPARE_I } Operation;
typedef struct { const char *name; Operation op; unsigned width, argc; } Api;
#define STR_API(stem, op, argc) {stem "A", op, 1, argc}, {stem "W", op, 2, argc}
static const Api exports[] = {
    STR_API("lstrlen", LENGTH, 1), STR_API("lstrcpy", COPY, 2), STR_API("lstrcpyn", COPY_N, 3),
    STR_API("lstrcat", CONCAT, 2), STR_API("lstrcmp", COMPARE, 2), STR_API("lstrcmpi", COMPARE_I, 2)
};
#undef STR_API

typedef struct { const uint8_t *data; size_t length; } String;
typedef struct {
    R86Process *process;
    const Api *api;
    uint32_t a[3];
    uint32_t *value;
} Call;

/* limit counts whole guest characters (ANSI bytes or UTF-16 units). A bounded
 * copy can end at its limit without ever needing to read the following unit. */
static int scan(Call *c, uint32_t va, size_t limit, String *s)
{
    *s = (String){0};
    if (!limit) return 1;
    unsigned width = c->api->width;
    s->data = r86_process_span(c->process, va, width, 0);
    if (!s->data) return 0;
    const R86PeImage *image = c->process->image;
    size_t available = (image->size - (va - image->base)) / width;
    size_t count = available < limit ? available : limit;
    if (width == 1) {
        const uint8_t *nul = memchr(s->data, 0, count);
        if (nul) { s->length = (size_t)(nul - s->data); return 1; }
        s->length = count;
    } else {
        while (s->length < count && pe_u16(s->data + 2*s->length)) ++s->length;
        if (s->length < count) return 1;
    }
    return s->length == limit;
}

static int copy(Call *c)
{
    uint32_t dst = c->a[0], src = c->a[1];
    if (c->api->op == COPY_N && !c->a[2]) { *c->value = dst; return 1; }
    String target = {0}, source;
    if (c->api->op == CONCAT && !scan(c, dst, SIZE_MAX, &target)) return 1;
    size_t limit = c->api->op == COPY_N ? c->a[2] - 1u : SIZE_MAX;
    if (!scan(c, src, limit, &source)) return 1;
    unsigned width = c->api->width;
    size_t bytes = source.length * width;
    uint32_t start = dst + (uint32_t)(target.length * width);
    uint8_t *out = r86_process_span(c->process, start, bytes + width, 1);
    if (!out) return 1; /* Win32 lstrcpy/lstrcat return NULL for inaccessible buffers. */
    if (bytes) memmove(out, source.data, bytes);
    memset(out + bytes, 0, width);
    *c->value = dst;
    return 1;
}

#ifdef _WIN32
static int collate(Call *c, const String *a, const String *b)
{
    size_t width = c->api->width;
    size_t xsize = (a->length + 1) * width, ysize = (b->length + 1) * width;
    void *x = malloc(xsize), *y = malloc(ysize);
    if (!x || !y) { free(y); free(x); return 0; }
    memcpy(x, a->data, xsize); memcpy(y, b->data, ysize);
    int result;
    if (width == 1) result = c->api->op == COMPARE ? lstrcmpA(x, y) : lstrcmpiA(x, y);
    else result = c->api->op == COMPARE ? lstrcmpW(x, y) : lstrcmpiW(x, y);
    free(y); free(x);
    *c->value = (uint32_t)result;
    return 1;
}
#else
/* Portable tests use ASCII command switches with fixed case folding. Compare
 * other code units numerically; Windows uses the host thread's NLS collation. */
static unsigned unit(const uint8_t *p, unsigned width) { return width == 1 ? *p : pe_u16(p); }

static unsigned ascii_lower(unsigned ch) { return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch; }

static int collate(Call *c, const String *a, const String *b)
{
    size_t n = a->length < b->length ? a->length : b->length;
    unsigned width = c->api->width;
    int case_order = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned x = unit(a->data + i*width, width), y = unit(b->data + i*width, width);
        unsigned left = ascii_lower(x), right = ascii_lower(y);
        if (left != right) { *c->value = left > right ? 1 : UINT32_MAX; return 1; }
        if (!case_order && x != y && c->api->op == COMPARE)
            case_order = x == left ? -1 : 1;
    }
    *c->value = a->length == b->length ? (uint32_t)case_order :
                a->length > b->length ? 1 : UINT32_MAX;
    return 1;
}
#endif

static int compare(Call *c)
{
    if (!c->a[0] || !c->a[1]) {
        *c->value = (c->a[0] != 0) - (c->a[1] != 0);
        return 1;
    }
    String a, b;
    if (!scan(c, c->a[0], SIZE_MAX, &a)) { *c->value = c->a[0]; return -1; }
    if (!scan(c, c->a[1], SIZE_MAX, &b)) { *c->value = c->a[1]; return -1; }
    return collate(c, &a, &b);
}

static const Api *find(const char *name)
{
    for (size_t i = 0; i < sizeof exports / sizeof exports[0]; ++i)
        if (!strcmp(exports[i].name, name)) return &exports[i];
    return NULL;
}

int r86_lstring_supported(const char *name) { return find(name) != NULL; }

int r86_lstring_dispatch(R86Process *process, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value)
{
    const Api *api = find(name);
    if (!api) return 0;
    Call c = {.process = process, .api = api, .value = value};
    const uint8_t *args = r86_process_span(process, args_va, 4*api->argc, 0);
    if (!args || *argc < api->argc) { *value = args_va; return -1; }
    for (unsigned i = 0; i < api->argc; ++i) c.a[i] = pe_u32(args + 4*i);
    *argc = api->argc;
    *value = 0;
    if (api->op == COMPARE || api->op == COMPARE_I) return compare(&c);
    if (api->op == LENGTH) {
        String s;
        if (scan(&c, c.a[0], SIZE_MAX, &s)) *value = (uint32_t)s.length;
        return 1;
    }
    return copy(&c);
}
