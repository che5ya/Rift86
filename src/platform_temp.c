/* Temporary names are relative to the same disk mount as CreateFileW. */
#include "platform_path.h"
#include "file_host.h"
#include "pe_bytes.h"

static uint32_t failed(R86PlatformCall *c, uint32_t error)
{
    c->bridge->last_error = error;
    return 0;
}

static void put_char(uint8_t *out, uint16_t ch)
{
    out[0] = (uint8_t)ch;
    out[1] = (uint8_t)(ch >> 8);
}

static uint32_t temp_path(R86PlatformCall *c)
{
    static const uint8_t root[] = {'R', 0, ':', 0, '\\', 0, 0, 0};
    unsigned units = sizeof root / 2;
    if (c->a[0] < units) return units;
    uint8_t *out = r86_platform_range(c, c->a[1], sizeof root, true);
    if (!out) return 0;
    for (unsigned i = 0; i < sizeof root; ++i) out[i] = root[i];
    return units - 1;
}

static unsigned append_prefix(R86PlatformCall *c, uint16_t *leaf)
{
    uint32_t va = c->a[1];
    if (!va) return 0;
    unsigned i = 0;
    for (; i < 3; ++i) {
        if (va > UINT32_MAX - i * 2) { c->fault = true; c->fault_va = va; break; }
        const uint8_t *p = r86_platform_range(c, va + i * 2, 2, false);
        if (!p || !(leaf[i] = pe_u16(p))) break;
    }
    return i;
}

static void append_id(uint16_t *leaf, uint16_t id)
{
    static const char digits[] = "0123456789ABCDEF";
    for (unsigned i = 0; i < 4; ++i) leaf[i] = (uint16_t)digits[(id >> (4 * (3 - i))) & 15];
    leaf[4] = '.';
    leaf[5] = 't';
    leaf[6] = 'm';
    leaf[7] = 'p';
    leaf[8] = 0;
}

static uint32_t reserve_name(R86PlatformCall *c, R86GuestPath *path, uint16_t *suffix)
{
    for (unsigned tries = 0; tries < UINT16_MAX; ++tries) {
        uint16_t id = ++c->bridge->temp_serial;
        if (!id) id = ++c->bridge->temp_serial;
        append_id(suffix, id);
        R86CreateFile file = {.access = UINT32_C(0x40000000), .creation = 1, .attributes = 0x80};
        uint32_t error = r86_platform_open(path, &file);
        if (error == 80 || error == 183) continue;
        if (error) return failed(c, error);
        r86_host_close(file.handle);
        return id;
    }
    return failed(c, 80);
}

static uint32_t temp_name(R86PlatformCall *c)
{
    R86GuestPath path = {0};
    uint32_t error = r86_platform_path(c, c->a[0], &path);
    if (c->fault) return 0;
    if (error) return failed(c, error);
    unsigned len = 0;
    while (path.name[len]) ++len;
    if (len > R86_PATH_UNITS - 18) return failed(c, 206);
    uint32_t attributes;
    error = r86_platform_attributes(&path, &attributes);
    if (error || !(attributes & 0x10)) return failed(c, error ? error : 267);
    if (len) path.name[len++] = '\\';
    uint16_t *leaf = path.name + len;
    unsigned prefix = append_prefix(c, leaf);
    if (c->fault) return 0;
    uint32_t id = c->a[2];
    append_id(leaf + prefix, (uint16_t)id);
    if (!r86_file_valid_leaf(leaf, prefix + 8)) return failed(c, 123);
    unsigned units = len + prefix + 9;
    uint8_t *out = r86_platform_range(c, c->a[3], 2 * (3 + units), true);
    if (!out) return 0;
    if (!id) id = reserve_name(c, &path, leaf + prefix);
    if (!id) return 0;
    put_char(out, 'R');
    put_char(out + 2, ':');
    put_char(out + 4, '\\');
    for (unsigned i = 0; i < units; ++i) put_char(out + 6 + 2 * i, path.name[i]);
    return id;
}

uint32_t r86_platform_temp(R86PlatformCall *c)
{
    return c->operation == R86P_GetTempPathW ? temp_path(c) : temp_name(c);
}
