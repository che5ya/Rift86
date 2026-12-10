#include "platform_path.h"
#include "pe_bytes.h"

#include <string.h>

static bool separator(uint16_t c) { return c == '/' || c == '\\'; }

/* Resolve dot segments before opening files. A parent is valid only inside
 * the mount; host symlinks and reparse points are checked by the disk bridge. */
static uint32_t component(R86GuestPath *out, unsigned *used, const uint16_t *raw,
                          unsigned count, bool pattern)
{
    if (!count || (count == 1 && raw[0] == '.')) return 0;
    if (count == 2 && raw[0] == '.' && raw[1] == '.') {
        if (!*used) return 123;
        while (*used && out->name[*used-1] != '\\') --*used;
        if (*used) --*used;
        return 0;
    }
    uint16_t leaf[R86_PATH_UNITS];
    memcpy(leaf, raw, count * sizeof *leaf);
    if (pattern) {
        for (unsigned i = 0; i < count; ++i)
            if (leaf[i] == '*' || leaf[i] == '?') leaf[i] = 'a';
    }
    if (!r86_file_valid_leaf(leaf, count)) return 123;
    if (*used + (*used != 0) + count >= R86_PATH_UNITS) return 206;
    if (*used) out->name[(*used)++] = '\\';
    memcpy(out->name + *used, raw, count * sizeof *raw);
    *used += count;
    return 0;
}


static uint32_t read_path(R86PlatformCall *c, uint32_t va, uint16_t *raw, unsigned *length)
{
    if (!va) return 87; /* ERROR_INVALID_PARAMETER */
    for (unsigned size = 0; size < R86_PATH_UNITS; ++size) {
        if ((uint64_t)va + 2 * size + 1 > UINT32_MAX) {
            c->fault = true;
            c->fault_va = va;
            return 0;
        }
        const uint8_t *p = r86_platform_range(c, va + 2 * size, 2, false);
        if (!p) return 0;
        raw[size] = pe_u16(p);
        if (!raw[size]) {
            *length = size;
            return 0;
        }
    }
    return 206; /* ERROR_FILENAME_EXCED_RANGE */
}

static uint32_t normalize_path(const R86PlatformCall *c, const uint16_t *raw, unsigned size,
                               R86GuestPath *out, bool search)
{
    unsigned used = 0;
    if (!size || (size > 1 && separator(raw[0]) && separator(raw[1]))) return 123;
    if (search && separator(raw[size - 1])) return 123;
    unsigned at = 0;
    if (size >= 2 && raw[1] == ':') {
        if (raw[0] != 'R' && raw[0] != 'r') return 123;
        at = 2;
    }
    if (at < size && separator(raw[at])) {
        ++at; /* Drive-absolute, or rooted on the current drive. */
    } else {
        while (c->bridge->current_dir[used]) ++used;
        memcpy(out->name, c->bridge->current_dir, used * sizeof *raw);
    }
    while (at < size) {
        unsigned first = at;
        while (at < size && !separator(raw[at])) ++at;
        uint32_t err = component(out, &used, raw + first, at - first, search && at == size);
        if (err) return err;
        while (at < size && separator(raw[at])) ++at;
    }
    out->name[used] = 0;
    return 0;
}

static uint32_t decode_path(R86PlatformCall *c, uint32_t va, R86GuestPath *out, bool search, bool *trailing)
{
    uint16_t raw[R86_PATH_UNITS];
    unsigned size = 0;
    uint32_t error = read_path(c, va, raw, &size);
    if (error || c->fault) return error;
    if (trailing) *trailing = size && separator(raw[size - 1]);
    return normalize_path(c, raw, size, out, search);
}

uint32_t r86_platform_path(R86PlatformCall *c, uint32_t va, R86GuestPath *out)
{
    return decode_path(c, va, out, false, NULL);
}

uint32_t r86_platform_search_path(R86PlatformCall *c, uint32_t va, R86GuestPath *out)
{
    return decode_path(c, va, out, true, NULL);
}

static void write_full_path(uint8_t *out, const R86GuestPath *path, unsigned length, bool trailing)
{
    static const uint8_t root[] = {'R', 0, ':', 0, '\\', 0};
    memcpy(out, root, sizeof root);
    out += sizeof root;
    for (unsigned i = 0; i < length; ++i) {
        out[2 * i] = (uint8_t)path->name[i];
        out[2 * i + 1] = (uint8_t)(path->name[i] >> 8);
    }
    if (trailing) {
        out[2 * length] = '\\';
        out[2 * length + 1] = 0;
        ++length;
    }
    out[2 * length] = out[2 * length + 1] = 0;
}

static uint32_t full_path_result(R86PlatformCall *c, const R86GuestPath *path, bool trailing)
{
    const uint32_t *args = c->a + (c->operation == R86P_SearchPathW ? 3 : 1);
    unsigned length = 0, leaf = 0;
    for (; path->name[length]; ++length)
        if (path->name[length] == '\\') leaf = length + 1;
    trailing = trailing && length != 0;
    unsigned units = 3 + length + trailing + 1;
    if (units > R86_PATH_UNITS) { c->bridge->last_error = 206; return 0; }
    if (args[0] < units) return units;
    uint8_t *out = r86_platform_range(c, args[1], 2 * units, true);
    if (!out) return 0;
    uint8_t *part = args[2] ? r86_platform_range(c, args[2], 4, true) : NULL;
    if (args[2] && !part) return 0;
    write_full_path(out, path, length, trailing);
    if (part) r86_put_u32(part, length && !trailing ? args[1] + 2 * (3 + leaf) : 0);
    return units - 1;
}

uint32_t r86_platform_full_path(R86PlatformCall *c)
{
    R86GuestPath path;
    bool trailing = false;
    uint32_t error = decode_path(c, c->a[0], &path, false, &trailing);
    if (c->fault) return 0;
    if (error) { c->bridge->last_error = error; return 0; }
    return full_path_result(c, &path, trailing);
}

static uint32_t probe_file(R86PlatformCall *c, const uint16_t *name, unsigned length, R86GuestPath *out)
{
    if (!length || separator(name[length - 1])) return 123;
    uint32_t error = normalize_path(c, name, length, out, false);
    if (error) return error;
    uint32_t attributes = 0;
    error = r86_platform_attributes(out, &attributes);
    if (error == 3) return 2; /* A missing parent is also a failed search. */
    return !error && (attributes & 0x10) ? 2 : error;
}

static uint32_t append_extension(R86PlatformCall *c, uint16_t *file, unsigned *length, unsigned leaf)
{
    if (!c->a[2]) return 0;
    for (unsigned i = leaf; i < *length; ++i)
        if (file[i] == '.') return 0;
    uint16_t extension[R86_PATH_UNITS];
    unsigned size = 0;
    uint32_t error = read_path(c, c->a[2], extension, &size);
    if (error || c->fault) return error;
    if (*length + size >= R86_PATH_UNITS) return 206;
    if (size && !r86_file_valid_leaf(extension, size)) return 123;
    memcpy(file + *length, extension, size * sizeof *extension);
    *length += size;
    return 0;
}

static uint32_t search_locations(R86PlatformCall *c, const uint16_t *file, unsigned length, R86GuestPath *out)
{
    /* The guest module directory is the mount root. Search only guest paths. */
    uint16_t directories[R86_PATH_UNITS] = {'\\', ';', '.', 0};
    unsigned total = 3;
    if (c->a[0]) {
        uint32_t error = read_path(c, c->a[0], directories, &total);
        if (error || c->fault) return error;
    }
    for (unsigned at = 0; at <= total; ++at) {
        unsigned start = at;
        while (at < total && directories[at] != ';') ++at;
        unsigned size = at - start;
        bool separator_needed = size && !separator(directories[at - 1]);
        uint16_t candidate[R86_PATH_UNITS];
        if (size + separator_needed + length >= R86_PATH_UNITS) continue;
        memcpy(candidate, directories + start, size * sizeof *candidate);
        if (separator_needed) candidate[size++] = '\\';
        memcpy(candidate + size, file, length * sizeof *candidate);
        if (!probe_file(c, candidate, size + length, out)) return 0;
    }
    return 2;
}

uint32_t r86_platform_find_path(R86PlatformCall *c)
{
    R86GuestPath path;
    uint16_t file[R86_PATH_UNITS];
    unsigned length = 0, leaf = 0;
    uint32_t error = read_path(c, c->a[1], file, &length);
    if (c->fault) return 0;
    if (error) { c->bridge->last_error = error; return 0; }
    for (unsigned i = 0; i < length; ++i)
        if (separator(file[i]) || file[i] == ':') leaf = i + 1;
    error = length == leaf ? 123 : append_extension(c, file, &length, leaf);
    if (!error && !c->fault)
        error = leaf ? probe_file(c, file, length, &path) : search_locations(c, file, length, &path);
    if (c->fault) return 0;
    if (error) { c->bridge->last_error = error; return 0; }
    return full_path_result(c, &path, false);
}
