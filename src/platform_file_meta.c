#include "platform_internal.h"
#include "platform_path.h"
#include "platform_host.h"
#include "pe_bytes.h"

static uint32_t failure(R86PlatformCall *c, uint32_t error)
{
    c->bridge->last_error = error;
    return 0;
}

static void put_u64(uint8_t *out, uint64_t value)
{
    r86_put_u32(out, (uint32_t)value);
    r86_put_u32(out + 4, (uint32_t)(value >> 32));
}

static void put_attributes(uint8_t *out, const R86FileInfo *info)
{
    r86_put_u32(out, info->attributes);
    put_u64(out + 4, info->created);
    put_u64(out + 12, info->accessed);
    put_u64(out + 20, info->modified);
}

static uint32_t file_info(R86PlatformCall *c)
{
    uint8_t *out = r86_platform_range(c, c->a[1], 52, true);
    if (!out) return 0;
    uintptr_t native;
    uint32_t err = r86_platform_file_handle(c, c->a[0], &native);
    R86FileInfo f;
    if (!err) err = r86_platform_info(native, &f);
    if (err) return failure(c, err);
    put_attributes(out, &f);
    r86_put_u32(out + 28, f.volume);
    r86_put_u32(out + 32, (uint32_t)(f.size >> 32));
    r86_put_u32(out + 36, (uint32_t)f.size);
    r86_put_u32(out + 40, f.links);
    r86_put_u32(out + 44, (uint32_t)(f.index >> 32));
    r86_put_u32(out + 48, (uint32_t)f.index);
    return 1;
}

static uint32_t set_times(R86PlatformCall *c)
{
    const uint64_t *args[3] = {NULL, NULL, NULL};
    uint64_t times[3];
    for (unsigned i = 0; i < 3; ++i) {
        if (!c->a[i + 1]) continue;
        const uint8_t *p = r86_platform_range(c, c->a[i + 1], 8, false);
        if (!p) return 0;
        times[i] = (uint64_t)pe_u32(p + 4) << 32 | pe_u32(p);
        args[i] = &times[i];
    }
    uint32_t id = c->a[0];
    uintptr_t native;
    uint32_t err = r86_platform_file_handle(c, id, &native);
    if (!err && (id > R86_FILE_HANDLES ||
        !(c->bridge->disk_access[id - 1] & UINT32_C(0x40000100)))) err = 5;
    if (!err) err = r86_platform_set_times(native, args[0], args[1], args[2]);
    return err ? failure(c, err) : 1;
}

static uint32_t attributes_ex(R86PlatformCall *c)
{
    if (c->a[1] || !c->a[2]) return failure(c, 87);
    uint8_t *out = r86_platform_range(c, c->a[2], 36, true);
    if (!out) return 0;
    R86GuestPath path;
    uint32_t error = r86_platform_path(c, c->a[0], &path);
    if (c->fault) return 0;
    R86FileInfo info;
    if (!error) error = r86_platform_attributes_ex(&path, &info);
    if (error) return failure(c, error);
    put_attributes(out, &info);
    r86_put_u32(out + 28, (uint32_t)(info.size >> 32));
    r86_put_u32(out + 32, (uint32_t)info.size);
    return 1;
}

static uint32_t extent_ex(R86PlatformCall *c)
{
    bool seek = c->operation == R86P_SetFilePointerEx;
    uint32_t out_va = c->a[seek ? 3 : 1];
    if (!seek && !out_va) return failure(c, 87);
    uint8_t *out = out_va ? r86_platform_range(c, out_va, 8, true) : NULL;
    if (c->fault) return 0;
    uintptr_t native;
    uint32_t error = r86_platform_file_handle(c, c->a[0], &native);
    uint64_t value;
    if (!error && seek) {
        int64_t offset = (int64_t)(int32_t)c->a[2] * INT64_C(4294967296) + c->a[1];
        error = r86_platform_seek(native, offset, c->a[4], &value);
    } else if (!error) error = r86_platform_size(native, &value);
    if (error) return failure(c, error);
    if (out) put_u64(out, value);
    return 1;
}

static uint32_t get_times(R86PlatformCall *c)
{
    uint8_t *out[3] = {NULL};
    for (unsigned i = 0; i < 3; ++i) {
        if (!c->a[i + 1]) continue;
        out[i] = r86_platform_range(c, c->a[i + 1], 8, true);
        if (!out[i]) return 0;
    }
    uintptr_t native;
    uint32_t error = r86_platform_file_handle(c, c->a[0], &native);
    R86FileInfo info;
    if (!error) error = r86_platform_info(native, &info);
    if (error) return failure(c, error);
    const uint64_t times[] = {info.created, info.accessed, info.modified};
    for (unsigned i = 0; i < 3; ++i)
        if (out[i]) put_u64(out[i], times[i]);
    return 1;
}

uint32_t r86_platform_file_meta(R86PlatformCall *c)
{
    switch (c->operation) {
    case R86P_GetFileInformationByHandle: return file_info(c);
    case R86P_GetFileTime: return get_times(c);
    case R86P_SetFileTime: return set_times(c);
    case R86P_GetFileAttributesExW: return attributes_ex(c);
    case R86P_GetFileSizeEx: case R86P_SetFilePointerEx: return extent_ex(c);
    default: return 0;
    }
}
