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


static uint32_t decode_path(R86PlatformCall *c, uint32_t va, R86GuestPath *out, bool search)
{
    if (!va) return 87; /* ERROR_INVALID_PARAMETER */
    uint16_t raw[R86_PATH_UNITS];
    unsigned size = 0, used = 0;
    for (; size < R86_PATH_UNITS; ++size) {
        if ((uint64_t)va + 2 * size + 1 > UINT32_MAX) {
            c->fault = true;
            c->fault_va = va;
            return 0;
        }
        const uint8_t *p = r86_platform_range(c, va + 2 * size, 2, false);
        if (!p) return 0;
        raw[size] = pe_u16(p);
        if (!raw[size]) break;
    }
    if (size == R86_PATH_UNITS) return 206; /* ERROR_FILENAME_EXCED_RANGE */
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

uint32_t r86_platform_path(R86PlatformCall *c, uint32_t va, R86GuestPath *out)
{
    return decode_path(c, va, out, false);
}

uint32_t r86_platform_search_path(R86PlatformCall *c, uint32_t va, R86GuestPath *out)
{
    return decode_path(c, va, out, true);
}
