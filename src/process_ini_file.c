#include "process_ini_file.h"
#include "platform_path.h"
#include "platform_host.h"
#include "pe_bytes.h"
#include "file_host.h"
#include <stdlib.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { MAX_INI_BYTES = 4 * 1024 * 1024 };

#ifndef _WIN32
static uint16_t ansi_unit(uint8_t byte)
{
    /* Windows-1252, the portable process's ANSI code page. */
    static const uint16_t c1[] = {
        0x20ac,0x0081,0x201a,0x0192,0x201e,0x2026,0x2020,0x2021,
        0x02c6,0x2030,0x0160,0x2039,0x0152,0x008d,0x017d,0x008f,
        0x0090,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
        0x02dc,0x2122,0x0161,0x203a,0x0153,0x009d,0x017e,0x0178
    };
    return byte >= 0x80 && byte < 0xa0 ? c1[byte - 0x80] : byte;
}
#endif

static uint32_t decode(const uint8_t *raw, size_t size, R86IniFile *file)
{
    bool unicode = size >= 2 && pe_u16(raw) == 0xfeff;
    if (unicode && size % 2) return 13; /* Truncated UTF-16 code unit. */
    size_t count = unicode ? (size - 2) / 2 : size;
    uint16_t *text = calloc(count + 1, sizeof *text);
    if (!text) return 8;
    if (unicode) {
        for (size_t i = 0; i < count; ++i) text[i] = pe_u16(raw + 2 + 2 * i);
    } else if (size) {
#ifdef _WIN32
        int n = MultiByteToWideChar(CP_ACP, 0, (const char *)raw, (int)size, (WCHAR *)text, (int)count);
        if (!n) { uint32_t err = GetLastError(); free(text); return err; }
        count = (size_t)n;
#else
        for (size_t i = 0; i < size; ++i) text[i] = ansi_unit(raw[i]);
#endif
    }
    file->text = text;
    file->units = count;
    return 0;
}

static uint32_t read_ini(uintptr_t handle, R86IniFile *file)
{
    uint64_t length;
    uint32_t err = r86_platform_size(handle, &length);
    if (err) return err;
    if (length > MAX_INI_BYTES) return 223; /* ERROR_FILE_TOO_LARGE */
    uint32_t size = (uint32_t)length;
    uint8_t *raw = malloc(size ? size : 1);
    if (!raw) return 8;
    uint32_t done = 0;
    while (done < size) {
        uint32_t n = 0;
        err = r86_platform_io(handle, raw + done, size - done, false, &n);
        if (err || !n) break;
        done += n;
    }
    if (!err && done != size) err = 38; /* ERROR_HANDLE_EOF */
    if (!err) err = decode(raw, size, file);
    free(raw);
    return err;
}

uint32_t r86_ini_file(R86PlatformCall *c, uint32_t path_va, R86IniFile *file)
{
    if (!path_va) return 2; /* No selected guest profile. */
    const uint8_t *first = r86_platform_range(c, path_va, 2, false);
    if (!first) return 0;
    if (!pe_u16(first)) return 2;
    R86GuestPath path;
    uint32_t err = r86_platform_path(c, path_va, &path);
    if (err || c->fault) return err;
    R86CreateFile f = {.access = UINT32_C(0x80000000), .share = 1, .creation = 3, .attributes = 0x80};
    err = r86_platform_open(&path, &f);
    if (!err) {
        err = read_ini(f.handle, file);
        r86_host_close(f.handle);
    }
    return err;
}
