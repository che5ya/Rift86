#include "process_find.h"
#include "process_find_host.h"
#include "pe_bytes.h"
#include <stdlib.h>
#include <string.h>

/* The kernel32_yact wrappers use stdcall/2 for the search and CWD calls and
 * stdcall/1 for FindClose. All directory handles stay on the host. */
struct R86FindSearch {
    R86FindSearch *next;
    R86FindCursor *cursor;
    uint32_t id;
    uint16_t pattern[R86_PATH_UNITS];
};

static R86FindSearch **find_slot(R86FindBridge *b, uint32_t id)
{
    R86FindSearch **slot = &b->searches;
    while (*slot && (*slot)->id != id) slot = &(*slot)->next;
    return slot;
}

static void release(R86FindSearch *s)
{
    r86_find_host_close(s->cursor);
    free(s);
}

void r86_find_close(R86FindBridge *b)
{
    while (b->searches) {
        R86FindSearch *s = b->searches;
        b->searches = s->next;
        release(s);
    }
}

/* DOS *.* and a trailing .* also match names without extensions. */
static bool matches(R86FindSearch *s, const uint16_t *name)
{
    const uint16_t *p = s->pattern, *star = NULL, *retry = NULL;
    while (*name) {
        if (*p == '*') {
            star = ++p;
            retry = name;
        } else if (*p == '?' || (*p && r86_find_unit_equal(s->cursor, *p, *name))) {
            ++p;
            ++name;
        } else if (star) {
            p = star;
            name = ++retry;
        } else {
            return false;
        }
    }
    while (*p == '*') ++p;
    return !*p || (p[0] == '.' && p[1] == '*' && !p[2]);
}

static void put_time(uint8_t *out, uint64_t time)
{
    r86_put_u32(out, (uint32_t)time);
    r86_put_u32(out + 4, (uint32_t)(time >> 32));
}

static void put_name(uint8_t *out, const uint16_t *name)
{
    while (*name) {
        *out++ = (uint8_t)*name;
        *out++ = (uint8_t)(*name++ >> 8);
    }
}

/* WIN32_FIND_DATAW layout is fixed for x86 guests. */
static uint32_t next_match(R86FindSearch *s, uint8_t *out)
{
    R86FindEntry e;
    for (;;) {
        uint32_t err = r86_find_host_next(s->cursor, &e);
        if (err) return err;
        if (matches(s, e.name) || (e.alternate[0] && matches(s, e.alternate))) break;
    }
    memset(out, 0, 592);
    r86_put_u32(out, e.attributes);
    put_time(out + 4, e.created);
    put_time(out + 12, e.accessed);
    put_time(out + 20, e.written);
    r86_put_u32(out + 28, (uint32_t)(e.size >> 32));
    r86_put_u32(out + 32, (uint32_t)e.size);
    put_name(out + 44, e.name);
    put_name(out + 564, e.alternate);
    return 0;
}

static uint32_t first(R86FindBridge *b, R86GuestPath *dir, uint8_t *out, uint32_t *value)
{
    uint16_t *leaf = dir->name;
    for (uint16_t *p = leaf; *p; ++p)
        if (*p == '\\') leaf = p + 1;
    if (!*leaf) return 2;
    R86FindSearch *s = calloc(1, sizeof *s);
    if (!s) return 8;
    size_t length = 0;
    while (leaf[length]) ++length;
    memcpy(s->pattern, leaf, length * sizeof *leaf);
    if (leaf == dir->name) *leaf = 0;
    else leaf[-1] = 0;
    uint32_t err = r86_find_host_open(dir, &s->cursor);
    if (err) {
        free(s);
        return err;
    }
    err = next_match(s, out);
    if (err) {
        release(s);
        return err == 18 ? 2 : err;
    }
    do {
        b->serial = (b->serial + 1) & 0x000fffff;
        s->id = 0x70100000 | b->serial;
    } while (*find_slot(b, s->id));
    s->next = b->searches;
    b->searches = s;
    *value = s->id;
    return 0;
}

static uint32_t search(R86FindBridge *b, R86PlatformCall *c, bool initial, uint32_t *value)
{
    uint8_t *out = r86_platform_range(c, c->a[1], 592, true);
    if (!out) return 0;
    if (initial) {
        R86GuestPath path;
        *value = UINT32_MAX;
        uint32_t err = r86_platform_search_path(c, c->a[0], &path);
        if (err || c->fault) return err;
        return first(b, &path, out, value);
    }
    R86FindSearch *s = *find_slot(b, c->a[0]);
    if (!s) return 6;
    uint32_t err = next_match(s, out);
    *value = err == 0;
    return err;
}

static uint32_t close_search(R86FindBridge *b, uint32_t id, uint32_t *value)
{
    R86FindSearch **slot = find_slot(b, id);
    if (!*slot) return 6;
    R86FindSearch *s = *slot;
    *slot = s->next;
    release(s);
    *value = 1;
    return 0;
}

static void current_directory(R86PlatformCall *c, uint32_t *value)
{
    const uint16_t *dir = c->bridge->current_dir;
    unsigned tail = 0;
    while (dir[tail]) ++tail;
    uint32_t units = 3 + tail;
    *value = units + 1; /* Too small: return the size including the NUL. */
    if (c->a[0] < *value) return;
    uint8_t *out = r86_platform_range(c, c->a[1], 2 * *value, true);
    if (!out) return;
    const uint8_t root[] = {'R', 0, ':', 0, '\\', 0};
    memcpy(out, root, sizeof root);
    put_name(out + sizeof root, dir);
    out[2*units] = out[2*units + 1] = 0;
    *value = units;
}

static uint32_t set_directory(R86PlatformCall *c, uint32_t *value)
{
    R86GuestPath path = {0};
    uint32_t attrs = 0, err = r86_platform_path(c, c->a[0], &path);
    if (err || c->fault) return err;
    err = r86_platform_attributes(&path, &attrs);
    if (err) return err;
    if (!(attrs & 0x10)) return 267; /* ERROR_DIRECTORY */
    memcpy(c->bridge->current_dir, path.name, sizeof path.name);
    *value = 1;
    return 0;
}

typedef enum { FIND_UNKNOWN, FIND_FIRST, FIND_NEXT, FIND_CLOSE, FIND_CWD, FIND_SET_CWD } FindOp;
static FindOp lookup(const char *name)
{
    static const char *const names[] = {NULL, "FindFirstFileW", "FindNextFileW",
                                        "FindClose", "GetCurrentDirectoryW", "SetCurrentDirectoryW"};
    for (unsigned i = 1; i < sizeof names / sizeof names[0]; ++i)
        if (!strcmp(name, names[i])) return (FindOp)i;
    return FIND_UNKNOWN;
}

int r86_find_supported(const char *name)
{
    return lookup(name) != FIND_UNKNOWN;
}

int r86_find_dispatch(R86FindBridge *b, const char *name, uint32_t args_va,
                      uint32_t *argc, uint32_t *value)
{
    FindOp op = lookup(name);
    if (op == FIND_UNKNOWN) return 0;
    unsigned n = op == FIND_CLOSE || op == FIND_SET_CWD ? 1 : 2;
    R86PlatformCall c = {.bridge = b->platform};
    *value = args_va;
    if (*argc < n) return -1;
    *argc = n;
    uint8_t *args = r86_platform_range(&c, args_va, 4 * n, false);
    if (!args) return -1;
    for (unsigned i = 0; i < n; ++i) c.a[i] = pe_u32(args + 4 * i);
    uint32_t err = 0;
    *value = 0;
    if (op == FIND_FIRST || op == FIND_NEXT) err = search(b, &c, op == FIND_FIRST, value);
    else if (op == FIND_CLOSE) err = close_search(b, c.a[0], value);
    else if (op == FIND_SET_CWD) err = set_directory(&c, value);
    else current_directory(&c, value);
    if (c.fault) {
        *value = c.fault_va;
        return -1;
    }
    if (err) b->platform->last_error = err;
    return 1;
}
