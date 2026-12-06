#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#endif
#include "process_find_host.h"
#include "platform_host.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

struct R86FindCursor {
    HANDLE dir;
    bool started;
    size_t offset;
    union {
        FILE_ID_BOTH_DIR_INFO alignment;
        uint8_t bytes[16384];
    } records;
};

uint32_t r86_find_host_open(const R86GuestPath *directory, R86FindCursor **out)
{
    R86FindCursor *c = calloc(1, sizeof *c);
    if (!c) return ERROR_NOT_ENOUGH_MEMORY;
    uintptr_t handle;
    uint32_t err = r86_platform_open_dir(directory, &handle);
    if (err) {
        free(c);
        return err;
    }
    c->dir = (HANDLE)handle;
    c->offset = sizeof c->records;
    *out = c;
    return 0;
}

static uint32_t next_record(R86FindCursor *c, const FILE_ID_BOTH_DIR_INFO **out)
{
    size_t capacity = sizeof c->records.bytes;
    if (c->offset == capacity) {
        FILE_INFO_BY_HANDLE_CLASS kind = c->started ? FileIdBothDirectoryInfo : FileIdBothDirectoryRestartInfo;
        if (!GetFileInformationByHandleEx(c->dir, kind, c->records.bytes, (DWORD)capacity))
            return GetLastError();
        c->started = true;
        c->offset = 0;
    }
    size_t remaining = capacity - c->offset;
    size_t header = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
    if (remaining < header) return ERROR_INVALID_DATA;
    const FILE_ID_BOTH_DIR_INFO *item = (const void *)(c->records.bytes + c->offset);
    size_t span = item->NextEntryOffset ? item->NextEntryOffset : remaining;
    if (span > remaining || span < header || item->FileNameLength > span - header ||
        item->FileNameLength % sizeof(WCHAR) || item->NextEntryOffset % 8)
        return ERROR_INVALID_DATA;
    c->offset = item->NextEntryOffset ? c->offset + span : capacity;
    *out = item;
    return 0;
}

uint32_t r86_find_host_next(R86FindCursor *c, R86FindEntry *entry)
{
    for (;;) {
        const FILE_ID_BOTH_DIR_INFO *s;
        uint32_t err = next_record(c, &s);
        if (err) return err;
        size_t units = s->FileNameLength / sizeof(WCHAR);
        if (units >= R86_PATH_UNITS || (s->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        memset(entry, 0, sizeof *entry);
        memcpy(entry->name, s->FileName, s->FileNameLength);
        if (!r86_file_valid_leaf(entry->name, units)) continue;
        unsigned short_bytes = (unsigned char)s->ShortNameLength;
        if (short_bytes <= sizeof s->ShortName && short_bytes % 2 == 0)
            memcpy(entry->alternate, s->ShortName, short_bytes);
        entry->attributes = s->FileAttributes;
        entry->created = (uint64_t)s->CreationTime.QuadPart;
        entry->accessed = (uint64_t)s->LastAccessTime.QuadPart;
        entry->written = (uint64_t)s->LastWriteTime.QuadPart;
        entry->size = (s->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : (uint64_t)s->EndOfFile.QuadPart;
        return 0;
    }
}

bool r86_find_unit_equal(R86FindCursor *c, uint16_t a, uint16_t b)
{
    (void)c;
    WCHAR left = a, right = b;
    return a == b || CompareStringOrdinal(&left, 1, &right, 1, TRUE) == CSTR_EQUAL;
}

void r86_find_host_close(R86FindCursor *c)
{
    CloseHandle(c->dir);
    free(c);
}
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

struct R86FindCursor {
    DIR *dir;
    locale_t utf8;
};

uint32_t r86_find_host_open(const R86GuestPath *directory, R86FindCursor **out)
{
    uintptr_t handle;
    uint32_t err = r86_platform_open_dir(directory, &handle);
    if (err) return err;
    R86FindCursor *c = calloc(1, sizeof *c);
    if (!c) {
        close((int)handle);
        return 8;
    }
    c->dir = fdopendir((int)handle);
    if (!c->dir) {
        err = r86_platform_errno(errno);
        close((int)handle);
        free(c);
        return err;
    }
    c->utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!c->utf8) {
        err = r86_platform_errno(errno);
        closedir(c->dir);
        free(c);
        return err;
    }
    *out = c;
    return 0;
}

static size_t decode_name(uint16_t *name, const char *utf8)
{
    mbstate_t state = {0};
    size_t left = strlen(utf8), used = 0;
    while (left) {
        wchar_t ch;
        size_t n = mbrtowc(&ch, utf8, left, &state);
        if (n > left || !n || (uint32_t)ch > 0x10ffff) return 0;
        uint32_t scalar = (uint32_t)ch;
        if (scalar > 0xffff) {
            if (used >= R86_PATH_UNITS - 2) return 0;
            name[used++] = (uint16_t)(0xd800 + ((scalar - 0x10000) >> 10));
            scalar = 0xdc00 + ((scalar - 0x10000) & 0x3ff);
        }
        if (used >= R86_PATH_UNITS - 1) return 0;
        name[used++] = (uint16_t)scalar;
        left -= n;
        utf8 += n;
    }
    name[used] = 0;
    return used;
}

static uint64_t filetime(struct timespec t)
{
    if (t.tv_sec < -INT64_C(11644473600)) return 0;
    uint64_t seconds = (uint64_t)t.tv_sec + UINT64_C(11644473600);
    return seconds * UINT64_C(10000000) + (uint64_t)t.tv_nsec / 100;
}

uint32_t r86_find_host_next(R86FindCursor *c, R86FindEntry *entry)
{
    for (;;) {
        errno = 0;
        struct dirent *de = readdir(c->dir);
        if (!de) return errno ? r86_platform_errno(errno) : 18;
        memset(entry, 0, sizeof *entry);
        locale_t old = uselocale(c->utf8);
        size_t units = decode_name(entry->name, de->d_name);
        uselocale(old);
        if (!r86_file_valid_leaf(entry->name, units)) continue;
        struct stat s;
        if (fstatat(dirfd(c->dir), de->d_name, &s, AT_SYMLINK_NOFOLLOW)) {
            if (errno == ENOENT) continue;
            return r86_platform_errno(errno);
        }
        if (!S_ISDIR(s.st_mode) && !S_ISREG(s.st_mode)) continue;
        entry->attributes = S_ISDIR(s.st_mode) ? 0x10 : 0x20;
        if (!(s.st_mode & 0222)) entry->attributes |= 1;
        entry->size = S_ISDIR(s.st_mode) ? 0 : (uint64_t)s.st_size;
        entry->accessed = filetime(s.st_atim);
        entry->written = filetime(s.st_mtim);
        return 0;
    }
}

bool r86_find_unit_equal(R86FindCursor *c, uint16_t a, uint16_t b)
{
    return a == b || towupper_l(a, c->utf8) == towupper_l(b, c->utf8);
}

void r86_find_host_close(R86FindCursor *c)
{
    freelocale(c->utf8);
    closedir(c->dir);
    free(c);
}
#endif
