/* Win86emu's kernel32 stubs declare four arguments for section and integer
 * reads and six for string reads. Guest paths resolve on the mounted drive. */
#include "process_ini.h"
#include "process_ini_file.h"
#include "pe_bytes.h"
#include <stdlib.h>
#include <string.h>

typedef enum { UNKNOWN, SECTION, STRING, INTEGER } Operation;
typedef struct { const uint16_t *p; size_t n; } Slice;
typedef struct { uint8_t *p; uint32_t cap; size_t count; } Output;
typedef struct {
    Operation op;
    Slice section, key, fallback;
    bool names, keys, found;
    Output out;
    uint32_t number;
} Query;

static Operation operation(const char *name)
{
    if (!strcmp(name, "GetPrivateProfileSectionW")) return SECTION;
    if (!strcmp(name, "GetPrivateProfileStringW")) return STRING;
    if (!strcmp(name, "GetPrivateProfileIntW")) return INTEGER;
    return UNKNOWN;
}

int r86_ini_supported(const char *name)
{
    return operation(name) != UNKNOWN;
}

static bool space(uint16_t c) { return c == ' ' || c == '\t'; }
static Slice trim(Slice s)
{
    while (s.n && space(*s.p)) { ++s.p; --s.n; }
    while (s.n && space(s.p[s.n - 1])) --s.n;
    return s;
}

static uint16_t fold(uint16_t c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static bool equal(Slice a, Slice b)
{
    if (a.n != b.n) return false;
    for (size_t i = 0; i < a.n; ++i) if (fold(a.p[i]) != fold(b.p[i])) return false;
    return true;
}

static Slice unquote(Slice s)
{
    if (s.n >= 2 && (*s.p == '\'' || *s.p == '"') && s.p[s.n - 1] == *s.p) {
        ++s.p;
        s.n -= 2;
    }
    return s;
}

static uint32_t integer(Slice s)
{
    s = trim(unquote(s));
    size_t at = 0;
    bool negative = s.n && *s.p == '-';
    if (negative || (s.n && *s.p == '+')) ++at;
    unsigned radix = 10;
    if (at + 2 <= s.n && s.p[at] == '0' && fold(s.p[at + 1]) == 'X') { radix = 16; at += 2; }
    uint32_t val = 0;
    for (; at < s.n; ++at) {
        unsigned c = fold(s.p[at]);
        unsigned digit = c >= 'A' && c <= 'F' ? c - 'A' + 10 : c - '0';
        if (digit >= radix || (c > '9' && c < 'A')) break;
        val = val * radix + digit;
    }
    return negative ? 0u - val : val;
}

static void put(Output *out, size_t index, uint16_t c)
{
    out->p[2 * index] = (uint8_t)c;
    out->p[2 * index + 1] = (uint8_t)(c >> 8);
}

static void append(Output *out, Slice s)
{
    size_t space_left = out->cap > out->count ? out->cap - out->count : 0;
    size_t n = s.n < space_left ? s.n : space_left;
    for (size_t i = 0; i < n; ++i) put(out, out->count + i, s.p[i]);
    out->count += s.n;
}

static void unit(Output *out, uint16_t c) { append(out, (Slice){&c, 1}); }

static uint32_t finish(Query *q)
{
    if (q->op == INTEGER) return q->number;
    Output *o = &q->out;
    if (!o->cap) return 0;
    bool list = q->op == SECTION || q->names || q->keys;
    if (!list && !q->found) {
        while (q->fallback.n && q->fallback.p[q->fallback.n - 1] == ' ') --q->fallback.n;
        append(o, q->fallback);
    }
    if (o->count >= o->cap) {
        put(o, o->cap - 1, 0);
        if (list && o->cap > 1) put(o, o->cap - 2, 0);
        return o->cap - (list && o->cap > 1 ? 2u : 1u);
    }
    put(o, o->count, 0);
    if (list && !o->count && o->cap > 1) put(o, 1, 0);
    return (uint32_t)o->count;
}

static bool read_entry(Query *q, Slice line)
{
    size_t eq = 0;
    while (eq < line.n && line.p[eq] != '=') ++eq;
    Slice key = trim((Slice){line.p, eq}), val = {0};
    if (eq < line.n) val = trim((Slice){line.p + eq + 1, line.n - eq - 1});
    if (q->op == SECTION) {
        append(&q->out, key);
        if (eq < line.n) { unit(&q->out, '='); append(&q->out, val); }
        unit(&q->out, 0);
    } else if (q->keys) {
        if (key.n && eq < line.n) { append(&q->out, key); unit(&q->out, 0); }
    } else if (eq < line.n && equal(key, q->key)) {
        q->found = true;
        if (q->op == INTEGER) {
            if (val.n) q->number = integer(val);
        } else append(&q->out, unquote(val));
        return true;
    }
    return false;
}

static void parse(Query *q, const R86IniFile *file)
{
    size_t at = 0;
    bool selected = false;
    while (at < file->units && file->text[at]) {
        size_t begin = at;
        while (at < file->units && file->text[at] && file->text[at] != '\r' && file->text[at] != '\n') ++at;
        Slice line = trim((Slice){file->text + begin, at - begin});
        while (at < file->units && (file->text[at] == '\r' || file->text[at] == '\n')) ++at;
        if (!line.n || *line.p == ';') continue;
        if (*line.p == '[' && line.p[line.n - 1] == ']' && line.n >= 2) {
            if (selected && !q->names) break;
            Slice name = trim((Slice){line.p + 1, line.n - 2});
            selected = !q->names && equal(name, q->section);
            if (q->names && name.n) { append(&q->out, name); unit(&q->out, 0); }
        } else if (selected && read_entry(q, line)) break;
    }
}

static uint32_t read_string(R86PlatformCall *c, uint32_t va, Slice *s, uint16_t **copy)
{
    if (!va) return 0;
    const uint8_t *p = r86_platform_range(c, va, 2, false);
    if (!p) return 0;
    const R86PeImage *image = c->bridge->process->image;
    size_t units = (image->size - (va - image->base)) / 2, n = 0;
    while (n < units && pe_u16(p + 2 * n)) ++n;
    if (n == units) { c->fault = true; c->fault_va = va + (uint32_t)(2 * n); return 0; }
    if (!n) return 0;
    *copy = malloc(n * sizeof **copy);
    if (!*copy) return 8;
    for (size_t i = 0; i < n; ++i) (*copy)[i] = pe_u16(p + 2 * i);
    *s = (Slice){*copy, n};
    return 0;
}

static uint32_t prepare(R86PlatformCall *c, Query *q, uint16_t *copies[3])
{
    uint32_t *a = c->a;
    q->names = q->op == STRING && !a[0];
    q->keys = q->op == STRING && a[0] && !a[1];
    q->number = a[2];
    if (q->op != INTEGER) {
        unsigned i = q->op == SECTION ? 1 : 3;
        q->out.cap = a[i + 1];
        if (!a[i] || !q->out.cap || (q->op == SECTION && !a[0])) return 87;
        if (q->out.cap > UINT32_MAX / 2) { c->fault = true; c->fault_va = a[i]; return 0; }
        q->out.p = r86_platform_range(c, a[i], 2u * q->out.cap, true);
        if (c->fault) return 0;
    }
    uint32_t err = read_string(c, a[0], &q->section, &copies[0]);
    if (!err && !c->fault && q->op != SECTION && !q->names) err = read_string(c, a[1], &q->key, &copies[1]);
    if (!err && !c->fault && q->op == STRING && !q->names && !q->keys) err = read_string(c, a[2], &q->fallback, &copies[2]);
    q->section = trim(q->section);
    q->key = trim(q->key);
    return err;
}

int r86_ini_dispatch(R86PlatformBridge *b, const char *name, uint32_t args_va,
                     uint32_t *argc, uint32_t *value)
{
    Query q = {.op = operation(name)};
    if (q.op == UNKNOWN) return 0;
    unsigned n = q.op == STRING ? 6 : 4;
    const uint8_t *frame = r86_process_span(b->process, args_va, n * 4, 0);
    if (*argc < n || !frame) { *value = args_va; return -1; }
    *argc = n;
    R86PlatformCall c = {.bridge = b};
    for (unsigned i = 0; i < n; ++i) c.a[i] = pe_u32(frame + i * 4);
    uint16_t *copies[3] = {0};
    R86IniFile f = {0};
    uint32_t err = prepare(&c, &q, copies);
    *value = 0;
    if (!err && !c.fault) {
        err = r86_ini_file(&c, c.a[n - 1], &f);
        if (!err && !c.fault) parse(&q, &f);
        if (!c.fault) *value = finish(&q);
    }
    for (unsigned i = 0; i < 3; ++i) free(copies[i]);
    free(f.text);
    if (c.fault) { *value = c.fault_va; return -1; }
    b->last_error = err;
    return 1;
}
