/* The initial guest registry is read-only and describes the Windows RT target. */
#include "process_registry.h"
#include "pe_bytes.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define KEY_HANDLE_BASE UINT32_C(0x7b000000)
#define KEY_SERIAL_MAX UINT32_C(0x00ffffff)
enum { KEY_INVALID, CLASSES, USER, MACHINE, USERS, CONFIG, SOFTWARE, MICROSOFT, WINNT, CURRENT };
enum { READ_ACCESS = 0x20019, QUERY_VALUE = 1, ENUM_KEYS = 8, WOW64_VIEW = 0x300, KEY_NAME_UNITS = 256 };
static const struct { unsigned parent; const char *name; } subkeys[] = {
    [SOFTWARE] = {MACHINE, "Software"}, [MICROSOFT] = {SOFTWARE, "Microsoft"},
    [WINNT] = {MICROSOFT, "Windows NT"}, [CURRENT] = {WINNT, "CurrentVersion"}
};
static const struct { const char *name, *text; } version_values[] = {
    {"CurrentBuild", "9600"}, {"CurrentBuildNumber", "9600"}, {"CurrentVersion", "6.3"},
    {"ProductName", "Windows RT 8.1"}
};

struct R86RegistryHandle {
    R86RegistryHandle *next;
    uint32_t id, access;
    unsigned key;
};

typedef enum { OPEN, QUERY, ENUMERATE, CLOSE, REG_OPS } RegistryOp;
static const struct { const char *name; unsigned words; } exports[REG_OPS] = {
    [OPEN] = {"RegOpenKeyExW", 5}, [QUERY] = {"RegQueryValueExW", 6},
    [ENUMERATE] = {"RegEnumKeyW", 4}, [CLOSE] = {"RegCloseKey", 1}
};

typedef struct {
    R86Registry *registry;
    uint32_t a[6];
    uint32_t *value;
} RegistryCall;

static RegistryOp operation(const char *name)
{
    for (RegistryOp op = OPEN; op < REG_OPS; ++op)
        if (!strcmp(exports[op].name, name)) return op;
    return REG_OPS;
}

int r86_registry_supported(const char *name)
{
    return operation(name) != REG_OPS;
}

static int result(const RegistryCall *c, uint32_t error)
{
    *c->value = error; /* Registry APIs return LSTATUS directly. */
    return 1;
}

static uint8_t *span(const RegistryCall *c, uint32_t va, size_t bytes, int write)
{
    uint8_t *out = r86_process_span(c->registry->platform->process, va, bytes, write);
    if (!out) *c->value = va;
    return out;
}

static unsigned root(uint32_t handle)
{
    switch (handle) {
    case UINT32_C(0x80000000): return CLASSES;
    case UINT32_C(0x80000001): return USER;
    case UINT32_C(0x80000002): return MACHINE;
    case UINT32_C(0x80000003): return USERS;
    case UINT32_C(0x80000005): return CONFIG;
    default: return KEY_INVALID;
    }
}

static R86RegistryHandle **lookup(RegistryCall *c)
{
    R86RegistryHandle **entry = &c->registry->handles;
    while (*entry && (*entry)->id != c->a[0]) entry = &(*entry)->next;
    return entry;
}

static int read_name(RegistryCall *c, uint32_t va, char name[KEY_NAME_UNITS])
{
    name[0] = '\0';
    if (!va) return 0;
    for (unsigned i = 0; i < KEY_NAME_UNITS; ++i) {
        if (va > UINT32_MAX - 2 * i) { *c->value = va; return -1; }
        const uint8_t *unit = span(c, va + 2 * i, 2, 0);
        if (!unit) return -1;
        uint16_t ch = pe_u16(unit);
        if (ch > 127) return 2;
        name[i] = (char)ch;
        if (!ch) return 0;
    }
    return 206;
}

static unsigned child(unsigned parent, const char *name)
{
    for (unsigned i = SOFTWARE; i <= CURRENT; ++i)
        if (subkeys[i].parent == parent && r86_same_dll(subkeys[i].name, name)) return i;
    return KEY_INVALID;
}

static unsigned walk(unsigned parent, char *name)
{
    while (parent && *name) {
        char *next = strchr(name, '\\');
        if (next) *next = '\0';
        parent = child(parent, name);
        if (!next) break;
        name = next + 1;
    }
    return parent;
}

static int open_key(RegistryCall *c, unsigned parent)
{
    uint32_t access = c->a[3];
    if (c->a[2] || (access & WOW64_VIEW) == WOW64_VIEW) return result(c, 87);
    if (access & ~(uint32_t)(READ_ACCESS | WOW64_VIEW)) return result(c, 5);
    char name[KEY_NAME_UNITS];
    int error = read_name(c, c->a[1], name);
    if (error < 0) return -1;
    if (error) return result(c, (uint32_t)error);
    unsigned key = walk(parent, name);
    if (!key) return result(c, 2);
    uint8_t *out = span(c, c->a[4], 4, 1);
    if (!out) return -1;
    if (c->registry->serial == KEY_SERIAL_MAX) return result(c, 1450);
    R86RegistryHandle *h = malloc(sizeof *h);
    if (!h) return result(c, 8);
    *h = (R86RegistryHandle){c->registry->handles, KEY_HANDLE_BASE + ++c->registry->serial, access, key};
    c->registry->handles = h;
    r86_put_u32(out, h->id);
    return result(c, 0);
}

static void copy_utf16(uint8_t *out, const char *str, size_t units)
{
    for (size_t i = 0; i < units; ++i) {
        out[2 * i] = (uint8_t)str[i];
        out[2 * i + 1] = 0;
    }
}

static const char *find_value(unsigned key, const char *name)
{
    if (key == CURRENT)
        for (unsigned i = 0; i < sizeof version_values / sizeof version_values[0]; ++i)
            if (r86_same_dll(name, version_values[i].name)) return version_values[i].text;
    return NULL;
}

static int query_value(RegistryCall *c, unsigned key)
{
    if (c->a[2] || (c->a[4] && !c->a[5])) return result(c, 87);
    char name[KEY_NAME_UNITS];
    int error = read_name(c, c->a[1], name);
    if (error < 0) return -1;
    if (error) return result(c, (uint32_t)error);
    const char *text = find_value(key, name);
    if (!text) return result(c, 2);
    size_t units = strlen(text) + 1;
    uint32_t bytes = (uint32_t)units * 2;
    uint8_t *size = c->a[5] ? span(c, c->a[5], 4, 1) : NULL;
    if (c->a[5] && !size) return -1;
    uint8_t *type = c->a[3] ? span(c, c->a[3], 4, 1) : NULL;
    if (c->a[3] && !type) return -1;
    bool short_buffer = c->a[4] && pe_u32(size) < bytes;
    if (c->a[4] && !short_buffer) {
        uint8_t *data = span(c, c->a[4], bytes, 1);
        if (!data) return -1;
        copy_utf16(data, text, units);
    }
    if (type) r86_put_u32(type, 1); /* REG_SZ */
    if (size) r86_put_u32(size, bytes);
    return result(c, short_buffer ? 234 : 0);
}

static int enumerate(RegistryCall *c, unsigned key)
{
    unsigned index = c->a[1];
    for (unsigned i = SOFTWARE; i <= CURRENT; ++i) {
        if (subkeys[i].parent != key) continue;
        if (index) { --index; continue; }
        const char *name = subkeys[i].name;
        size_t units = strlen(name) + 1;
        if (c->a[3] < units) return result(c, 234);
        uint8_t *out = span(c, c->a[2], units * 2, 1);
        if (!out) return -1;
        copy_utf16(out, name, units);
        return result(c, 0);
    }
    return result(c, 259); /* ERROR_NO_MORE_ITEMS */
}

int r86_registry_dispatch(R86Registry *registry, const char *name, uint32_t args_va,
                           uint32_t *argc, uint32_t *value)
{
    RegistryOp op = operation(name);
    if (op == REG_OPS) return 0;
    RegistryCall c = {.registry=registry, .value=value};
    unsigned words = exports[op].words;
    const uint8_t *data = span(&c, args_va, 4 * words, 0);
    if (!data || *argc < words) { *value = args_va; return -1; }
    for (unsigned i = 0; i < words; ++i) c.a[i] = pe_u32(data + 4 * i);
    *argc = words;
    unsigned key = root(c.a[0]);
    R86RegistryHandle **slot = lookup(&c);
    R86RegistryHandle *h = *slot;
    if (h) key = h->key;
    if (!key) return result(&c, 6);
    if (op == OPEN) return open_key(&c, key);
    if (op == QUERY) return !h || (h->access & QUERY_VALUE) ? query_value(&c, key) : result(&c, 5);
    if (op == ENUMERATE) return !h || (h->access & ENUM_KEYS) ? enumerate(&c, key) : result(&c, 5);
    if (h) { *slot = h->next; free(h); }
    return result(&c, 0);
}

void r86_registry_close(R86Registry *registry)
{
    while (registry->handles) {
        R86RegistryHandle *h = registry->handles;
        registry->handles = h->next;
        free(h);
    }
}
