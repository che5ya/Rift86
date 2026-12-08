#include "platform_internal.h"
#include "platform_path.h"
#include "platform_host.h"
#include "platform_handles.h"
#include "file_host.h"
#include "pe_bytes.h"

static uint32_t failure(R86PlatformCall *c, uint32_t err, uint32_t result)
{
    c->bridge->last_error = err;
    return result;
}

static uint32_t handle(R86PlatformCall *c, uint32_t id, uintptr_t *native)
{
    if (id >= R86_STDIN_HANDLE && id <= R86_STDERR_HANDLE) {
        unsigned stream = id - R86_STDIN_HANDLE;
        if (c->bridge->closed_streams & (1u << stream)) return 6;
        return r86_platform_std(stream, native);
    }
    if (!id || id > R86_FILE_HANDLES || !c->bridge->files->handles[id - 1].id)
        return 6;
    *native = c->bridge->files->handles[id - 1].native;
    return 0;
}

static uint32_t get_std(R86PlatformCall *c)
{
    uint32_t stream = UINT32_C(0xfffffff6) - c->a[0]; /* STD_INPUT_HANDLE = -10. */
    if (stream > 2) return failure(c, 87, UINT32_MAX);
    uintptr_t native;
    uint32_t err = r86_platform_std(stream, &native);
    if (err) return failure(c, err, 0);
    return R86_STDIN_HANDLE + stream;
}

static uint32_t file_type(R86PlatformCall *c)
{
    uintptr_t native;
    uint32_t error = handle(c, c->a[0], &native), type = 0;
    if (!error) error = r86_platform_file_type(native, &type);
    return type ? type : failure(c, error, 0);
}

static uint32_t close_file(R86PlatformCall *c)
{
    uint32_t id = c->a[0];
    if (id == UINT32_MAX) return 1; /* Current-process pseudo-handle. */
    uintptr_t native;
    uint32_t err = handle(c, id, &native);
    if (err) return failure(c, err, 0);
    if (id >= R86_STDIN_HANDLE && id <= R86_STDERR_HANDLE)
        c->bridge->closed_streams |= 1u << (id - R86_STDIN_HANDLE);
    else {
        c->bridge->files->handles[id - 1].id = 0;
        if (!r86_host_close(native)) return failure(c, 6, 0);
    }
    return 1;
}

static uint32_t create(R86PlatformCall *c)
{
    R86CreateFile f = {.access = c->a[1], .share = c->a[2], .creation = c->a[4],
                       .attributes = c->a[5]};
    /* Synchronous regular files. FILE_FLAG_SEQUENTIAL_SCAN and the usual
     * attributes are accepted; asynchronous/device/backup opens are omitted. */
    if ((f.access & ~UINT32_C(0xc0000180)) || f.share > 7 || c->a[3] || c->a[6] ||
        f.creation < 1 || f.creation > 5 || (f.attributes & ~UINT32_C(0x0a2001a7)))
        return failure(c, 87, UINT32_MAX);
    if ((f.creation == 2 || f.creation == 5) && !(f.access & UINT32_C(0x40000000)))
        return failure(c, 5, UINT32_MAX);
    R86GuestPath path;
    uint32_t err = r86_platform_path(c, c->a[0], &path);
    if (err || c->fault) return failure(c, err, UINT32_MAX);
    for (uint32_t i = 0; i < R86_FILE_HANDLES; ++i) {
        R86FileHandle *h = &c->bridge->files->handles[i];
        if (h->id) continue;
        err = r86_platform_open(&path, &f);
        if (err) return failure(c, err, UINT32_MAX);
        if (f.creation == 2 || f.creation == 4) c->bridge->last_error = f.success_error;
        c->bridge->disk_access[i] = f.access;
        h->native = f.handle;
        h->id = i + 1;
        return h->id;
    }
    return failure(c, 4, UINT32_MAX);
}

static uint32_t read_write(R86PlatformCall *c)
{
    if (!c->a[3]) return failure(c, 87, 0);
    uint8_t *count = r86_platform_range(c, c->a[3], 4, true);
    bool output = c->operation == R86P_WriteFile;
    uint8_t zero_byte = 0;
    uint8_t *data = c->a[2] ? r86_platform_range(c, c->a[1], c->a[2], !output) : &zero_byte;
    if (!count || !data) return 0;
    r86_put_u32(count, 0);
    if (c->a[4]) return failure(c, 87, 0); /* No overlapped I/O. */
    uintptr_t native;
    uint32_t err = handle(c, c->a[0], &native), done = 0;
    if (err) return failure(c, err, 0);
    uint32_t id = c->a[0];
    if (id && id <= R86_FILE_HANDLES && !(c->bridge->disk_access[id - 1] &
        (output ? UINT32_C(0x40000000) : UINT32_C(0x80000000)))) return failure(c, 5, 0);
    err = r86_platform_io(native, data, c->a[2], output, &done);
    r86_put_u32(count, done);
    return err ? failure(c, err, 0) : 1;
}

static uint32_t extent(R86PlatformCall *c)
{
    bool seek = c->operation == R86P_SetFilePointer;
    uint32_t hi_va = c->a[seek ? 2 : 1];
    uint8_t *high = hi_va ? r86_platform_range(c, hi_va, 4, true) : NULL;
    if (c->fault) return UINT32_MAX;
    uintptr_t native;
    uint32_t err = handle(c, c->a[0], &native);
    uint64_t result = 0;
    if (!err && seek) {
        int64_t offset = high ? (int64_t)(int32_t)pe_u32(high) * INT64_C(4294967296) + c->a[1]
                              : (int64_t)(int32_t)c->a[1];
        err = r86_platform_seek(native, offset, c->a[3], &result);
    } else if (!err) err = r86_platform_size(native, &result);
    if (err) return failure(c, err, UINT32_MAX);
    if (high) r86_put_u32(high, (uint32_t)(result >> 32));
    if ((uint32_t)result == UINT32_MAX) c->bridge->last_error = 0;
    return (uint32_t)result;
}

static uint32_t path_op(R86PlatformCall *c)
{
    bool mkdir = c->operation == R86P_CreateDirectoryW;
    R86GuestPath path;
    uint32_t err = r86_platform_path(c, c->a[0], &path), value = 0;
    if (!err && !c->fault) {
        if (mkdir) { err = c->a[1] ? 87 : r86_platform_mkdir(&path); value = !err; }
        else err = r86_platform_attributes(&path, &value);
    }
    return err ? failure(c, err, mkdir ? 0 : UINT32_MAX) : value;
}

static uint32_t long_path(R86PlatformCall *c)
{
    R86GuestPath path = {0}, result = {0};
    uint32_t error = r86_platform_path(c, c->a[0], &path);
    if (c->fault) return 0;
    if (!error) error = r86_platform_long_name(&path, &result);
    if (error) return failure(c, error, 0);
    uint16_t name[R86_PATH_UNITS + 3] = {'R', ':', '\\'};
    unsigned n = 0;
    while (result.name[n]) {
        name[n + 3] = result.name[n];
        ++n;
    }
    /* Keep simple relative paths relative when they resolve under the current directory. */
    const uint8_t *raw = r86_platform_range(c, c->a[0], 2, false);
    uint16_t first = pe_u16(raw);
    bool drive = first == 'R' || first == 'r';
    const uint8_t *second = drive ? r86_platform_range(c, c->a[0] + 2, 2, false) : NULL;
    unsigned start = 0;
    if (first != '/' && first != '\\' && (!second || pe_u16(second) != ':')) {
        unsigned cwd = 0;
        while (c->bridge->current_dir[cwd] &&
               c->bridge->current_dir[cwd] == result.name[cwd]) ++cwd;
        if (!c->bridge->current_dir[cwd] && (!cwd || result.name[cwd] == '\\'))
            start = 3 + cwd + (cwd != 0);
    }
    unsigned length = n + 3 - start;
    if (!c->a[1] || c->a[2] <= length) return length + 1;
    uint8_t *out = r86_platform_range(c, c->a[1], (length + 1) * 2, true);
    if (!out) return 0;
    for (unsigned i = 0; i <= length; ++i) {
        out[2 * i] = (uint8_t)name[start + i];
        out[2 * i + 1] = (uint8_t)(name[start + i] >> 8);
    }
    return length;
}

static void put_time(uint8_t *out, uint64_t value)
{
    r86_put_u32(out, (uint32_t)value);
    r86_put_u32(out + 4, (uint32_t)(value >> 32));
}

static uint32_t file_info(R86PlatformCall *c)
{
    uint8_t *out = r86_platform_range(c, c->a[1], 52, true);
    if (!out) return 0;
    uintptr_t native;
    uint32_t err = handle(c, c->a[0], &native);
    R86FileInfo f;
    if (!err) err = r86_platform_info(native, &f);
    if (err) return failure(c, err, 0);
    r86_put_u32(out, f.attributes);
    put_time(out + 4, f.created);
    put_time(out + 12, f.accessed);
    put_time(out + 20, f.modified);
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
    uint32_t err = handle(c, id, &native);
    if (!err && (id > R86_FILE_HANDLES ||
        !(c->bridge->disk_access[id - 1] & UINT32_C(0x40000100)))) err = 5;
    if (!err) err = r86_platform_set_times(native, args[0], args[1], args[2]);
    return err ? failure(c, err, 0) : 1;
}

static uint32_t change_path(R86PlatformCall *c)
{
    R86GuestPath path;
    uint32_t err = r86_platform_path(c, c->a[0], &path);
    if (c->fault) return 0;
    if (err) return failure(c, err, 0);
    switch (c->operation) {
    case R86P_SetFileAttributesW: err = r86_disk_set_attributes(&path, c->a[1]); break;
    case R86P_RemoveDirectoryW: case R86P_DeleteFileW:
        err = r86_disk_remove(&path, c->operation == R86P_RemoveDirectoryW);
        break;
    default: {
        R86GuestPath destination;
        err = r86_platform_path(c, c->a[1], &destination);
        if (c->fault) return 0;
        /* This operation is a same-volume rename. No copy is performed and
         * no progress callback is invoked. Cross-volume copies fail. */
        uint32_t flags = c->operation == R86P_MoveFileW ? 0 : c->a[4];
        if (!err) err = r86_disk_move(&path, &destination, flags);
        break;
    }
    }
    return err ? failure(c, err, 0) : 1;
}

uint32_t r86_platform_file(R86PlatformCall *c)
{
    uintptr_t native;
    uint32_t err;
    switch (c->operation) {
    case R86P_GetLongPathNameW: return long_path(c);
    case R86P_GetFileInformationByHandle: return file_info(c);
    case R86P_SetFileTime: return set_times(c);
    case R86P_SetFileAttributesW: case R86P_RemoveDirectoryW: case R86P_DeleteFileW:
    case R86P_MoveFileW: case R86P_MoveFileWithProgressW: return change_path(c);
    case R86P_GetStdHandle: return get_std(c);
    case R86P_GetFileType: return file_type(c);
    case R86P_CreateFileW: return create(c);
    case R86P_CloseHandle: return close_file(c);
    case R86P_ReadFile: case R86P_WriteFile: return read_write(c);
    case R86P_GetFileSize: case R86P_SetFilePointer: return extent(c);
    case R86P_GetFileAttributesW: case R86P_CreateDirectoryW: return path_op(c);
    case R86P_GetFullPathNameW: return r86_platform_full_path(c);
    case R86P_SetEndOfFile:
        err = handle(c, c->a[0], &native);
        if (!err && (c->a[0] > R86_FILE_HANDLES ||
            !(c->bridge->disk_access[c->a[0] - 1] & UINT32_C(0x40000000)))) err = 5;
        if (!err) err = r86_platform_truncate(native);
        return err ? failure(c, err, 0) : 1;
    case R86P_GetConsoleMode: {
        uint8_t *p = r86_platform_range(c, c->a[1], 4, true);
        uint32_t mode;
        if (!p) return 0;
        err = handle(c, c->a[0], &native);
        if (!err) err = r86_platform_console(native, &mode);
        if (err) return failure(c, err, 0);
        r86_put_u32(p, mode);
        return 1;
    }
    default: return 0;
    }
}
