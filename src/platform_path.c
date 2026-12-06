#include "platform_path.h"
#include "pe_bytes.h"

#include <string.h>

static bool separator(uint16_t c) { return c == '/' || c == '\\'; }

/* Drive R is the guest's mounted test directory. Relative paths resolve
 * against that same directory. Parent traversal and device paths fail. */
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
    if (!size || separator(raw[0])) return 123;
    if (search && separator(raw[size - 1])) return 123;
    unsigned at = 0;
    if (size >= 3 && (raw[0] == 'R' || raw[0] == 'r') && raw[1] == ':' && separator(raw[2]))
        at = 3;
    while (at < size) {
        unsigned first = at;
        while (at < size && !separator(raw[at])) ++at;
        unsigned count = at - first;
        if (count && !(count == 1 && raw[first] == '.')) {
            uint16_t leaf[R86_PATH_UNITS];
            memcpy(leaf, raw + first, count * sizeof leaf[0]);
            if (search && at == size) {
                for (unsigned i = 0; i < count; ++i)
                    if (leaf[i] == '*' || leaf[i] == '?') leaf[i] = 'a';
            }
            if (!r86_file_valid_leaf(leaf, count)) return 123;
            if (used) out->name[used++] = '\\';
            memcpy(out->name + used, raw + first, count * sizeof raw[0]);
            used += count;
        }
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
