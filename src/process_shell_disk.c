#include "process_shell_disk.h"
#include "platform_path.h"
#include "pe_bytes.h"
#include <string.h>

static const char *const names[] = {"PathFileExistsW", "PathIsDirectoryW", "StrDupW", "StrDupA"};

static size_t operation(const char *name)
{
    size_t i = 0;
    while (i < sizeof names / sizeof *names && strcmp(names[i], name)) ++i;
    return i;
}

int r86_shell_file_supported(const char *name)
{
    return operation(name) < sizeof names / sizeof *names;
}

static int duplicate(R86LocalBridge *local, uint32_t va, unsigned unit, uint32_t *value)
{
    R86Process *p = local->platform->process;
    size_t bytes = 0;
    for (;;) {
        uint64_t at = (uint64_t)va + bytes;
        const uint8_t *ch = at <= UINT32_MAX ? r86_process_span(p, (uint32_t)at, unit, 0) : NULL;
        if (!ch) { *value = (uint32_t)at; return -1; }
        bytes += unit;
        if (unit == 1 ? !*ch : !pe_u16(ch)) break;
    }
    /* SHLWAPI returns a fixed LocalAlloc block, released by the caller's LocalFree. */
    *value = r86_local_alloc_fixed(local, (uint32_t)bytes);
    if (*value)
        memmove(r86_process_span(p, *value, bytes, 1), r86_process_span(p, va, bytes, 0), bytes);
    return 1;
}

int r86_shell_file_dispatch(R86LocalBridge *local, const char *name, uint32_t args_va,
                            uint32_t *argc, uint32_t *value)
{
    size_t op = operation(name);
    if (op == sizeof names / sizeof *names) return 0;
    R86PlatformCall call = {.bridge = local->platform};
    const uint8_t *frame = r86_platform_range(&call, args_va, 4, false);
    if (*argc < 1 || !frame) { *value = args_va; return -1; }
    *argc = 1;
    uint32_t va = pe_u32(frame);
    *value = 0;
    if (!va) return 1;
    if (op >= 2) return duplicate(local, va, op == 2 ? 2 : 1, value);
    R86GuestPath path;
    uint32_t flags = 0;
    uint32_t error = r86_platform_path(&call, va, &path);
    if (call.fault) { *value = call.fault_va; return -1; }
    if (!error) error = r86_platform_attributes(&path, &flags);
    if (error) local->platform->last_error = error;
    else *value = op == 0 ? 1 : flags & 0x10;
    return 1;
}
