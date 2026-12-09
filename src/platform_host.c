#ifndef _WIN32
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#endif
#include "platform_host.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

uint32_t r86_platform_std(unsigned index, uintptr_t *handle)
{
    HANDLE h = GetStdHandle((DWORD)(STD_INPUT_HANDLE - index));
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    *handle = (uintptr_t)h;
    return h ? 0 : ERROR_INVALID_HANDLE;
}

uint32_t r86_platform_file_type(uintptr_t handle, uint32_t *type)
{
    SetLastError(ERROR_SUCCESS);
    *type = GetFileType((HANDLE)handle);
    return *type == FILE_TYPE_UNKNOWN ? GetLastError() : 0;
}

uint32_t r86_platform_console(uintptr_t handle, uint32_t *mode)
{
    DWORD m;
    if (!GetConsoleMode((HANDLE)handle, &m)) return GetLastError();
    *mode = m;
    return 0;
}

uint32_t r86_platform_io(uintptr_t h, uint8_t *data, uint32_t n, bool write, uint32_t *out)
{
    DWORD count = 0;
    BOOL ok = write ? WriteFile((HANDLE)h, data, n, &count, NULL)
                    : ReadFile((HANDLE)h, data, n, &count, NULL);
    *out = count;
    return ok ? 0 : GetLastError();
}

uint32_t r86_platform_size(uintptr_t h, uint64_t *out)
{
    LARGE_INTEGER n;
    if (!GetFileSizeEx((HANDLE)h, &n)) return GetLastError();
    *out = (uint64_t)n.QuadPart;
    return 0;
}

uint32_t r86_platform_seek(uintptr_t h, int64_t offset, uint32_t method, uint64_t *out)
{
    LARGE_INTEGER distance, pos;
    distance.QuadPart = offset;
    if (!SetFilePointerEx((HANDLE)h, distance, &pos, method)) return GetLastError();
    *out = (uint64_t)pos.QuadPart;
    return 0;
}

uint32_t r86_platform_truncate(uintptr_t h)
{
    return SetEndOfFile((HANDLE)h) ? 0 : GetLastError();
}

static uint64_t ticks(FILETIME t)
{
    return (uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime;
}

uint32_t r86_platform_info(uintptr_t h, R86FileInfo *out)
{
    BY_HANDLE_FILE_INFORMATION f;
    if (!GetFileInformationByHandle((HANDLE)h, &f)) return GetLastError();
    out->attributes = f.dwFileAttributes;
    out->created = ticks(f.ftCreationTime);
    out->accessed = ticks(f.ftLastAccessTime);
    out->modified = ticks(f.ftLastWriteTime);
    out->size = (uint64_t)f.nFileSizeHigh << 32 | f.nFileSizeLow;
    out->volume = f.dwVolumeSerialNumber;
    out->links = f.nNumberOfLinks;
    out->index = (uint64_t)f.nFileIndexHigh << 32 | f.nFileIndexLow;
    return 0;
}

static const FILETIME *ft_value(FILETIME *out, const uint64_t *t)
{
    if (!t) return NULL;
    out->dwLowDateTime = (DWORD)*t;
    out->dwHighDateTime = (DWORD)(*t >> 32);
    return out;
}

uint32_t r86_platform_set_times(uintptr_t h, const uint64_t *created, const uint64_t *access,
                                const uint64_t *modified)
{
    FILETIME a, b, c;
    return SetFileTime((HANDLE)h, ft_value(&a, created), ft_value(&b, access),
                       ft_value(&c, modified)) ? 0 : GetLastError();
}
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

uint32_t r86_platform_errno(int error)
{
    switch (error) {
    case ENOENT: return 2;
    case ENOTDIR: return 3;
    case EBADF: return 6;
    case ENOMEM: return 8;
    case EEXIST: return 80;
    case ENOTEMPTY: return 145;
    case EXDEV: return 17;
    case ENOSPC: return 112;
    case ENAMETOOLONG: return 206;
    case EINVAL: return 87;
    case EPIPE: return 109;
    case EPERM: case ELOOP: case EACCES: case EISDIR: return 5;
    default: return 31; /* ERROR_GEN_FAILURE */
    }
}

uint32_t r86_platform_std(unsigned index, uintptr_t *h)
{
    if (fcntl((int)index, F_GETFD) < 0) return r86_platform_errno(errno);
    *h = index;
    return 0;
}

uint32_t r86_platform_file_type(uintptr_t handle, uint32_t *type)
{
    enum { DISK = 1, CHAR = 2, PIPE = 3 };
    struct stat s;
    if (fstat((int)handle, &s)) return r86_platform_errno(errno);
    *type = 0;
    if (S_ISREG(s.st_mode) || S_ISDIR(s.st_mode) || S_ISBLK(s.st_mode)) *type = DISK;
    else if (S_ISCHR(s.st_mode)) *type = CHAR;
    else if (S_ISFIFO(s.st_mode) || S_ISSOCK(s.st_mode)) *type = PIPE;
    return 0;
}

uint32_t r86_platform_console(uintptr_t handle, uint32_t *mode)
{
    struct termios t;
    if (tcgetattr((int)handle, &t)) return 6;
    if (handle == STDIN_FILENO)
        *mode = ((t.c_lflag & ISIG) ? 1u : 0) | ((t.c_lflag & ICANON) ? 2u : 0) |
                ((t.c_lflag & ECHO) ? 4u : 0);
    else
        *mode = (t.c_oflag & OPOST) ? 3 : 2;
    return 0;
}

uint32_t r86_platform_io(uintptr_t h, uint8_t *data, uint32_t n, bool output, uint32_t *out)
{
    ssize_t count;
    do { count = output ? write((int)h, data, n) : read((int)h, data, n); }
    while (count < 0 && errno == EINTR);
    if (count < 0) return r86_platform_errno(errno);
    *out = (uint32_t)count;
    return 0;
}

uint32_t r86_platform_size(uintptr_t h, uint64_t *out)
{
    struct stat s;
    if (fstat((int)h, &s)) return r86_platform_errno(errno);
    *out = (uint64_t)s.st_size;
    return 0;
}

uint32_t r86_platform_seek(uintptr_t h, int64_t offset, uint32_t method, uint64_t *out)
{
    static const int whence[] = {SEEK_SET, SEEK_CUR, SEEK_END};
    if (method >= 3) return 87;
    off_t pos = lseek((int)h, offset, whence[method]);
    if (pos < 0) return errno == EINVAL ? 131 : r86_platform_errno(errno);
    *out = (uint64_t)pos;
    return 0;
}

uint32_t r86_platform_truncate(uintptr_t h)
{
    off_t position = lseek((int)h, 0, SEEK_CUR);
    if (position < 0 || ftruncate((int)h, position)) return r86_platform_errno(errno);
    return 0;
}

static uint64_t ticks(struct timespec t)
{
    return UINT64_C(116444736000000000) + (uint64_t)t.tv_sec * UINT64_C(10000000) +
           (unsigned long)t.tv_nsec / 100;
}

void r86_platform_stat_info(int dir, const char *name, int flags, const struct stat *s, R86FileInfo *out)
{
    struct statx x;
    out->created = 0; /* Filesystems without a birth timestamp report zero. */
    if (statx(dir, name, flags, STATX_BTIME, &x) == 0 && (x.stx_mask & STATX_BTIME))
        out->created = ticks((struct timespec){(time_t)x.stx_btime.tv_sec, x.stx_btime.tv_nsec});
    out->attributes = (S_ISDIR(s->st_mode) ? 0x10u : 0x20u) | ((s->st_mode & 0222) ? 0u : 1u);
    out->accessed = ticks(s->st_atim);
    out->modified = ticks(s->st_mtim);
    out->size = (uint64_t)s->st_size;
    out->volume = (uint32_t)s->st_dev;
    out->links = (uint32_t)s->st_nlink;
    out->index = (uint64_t)s->st_ino;
}

uint32_t r86_platform_info(uintptr_t h, R86FileInfo *out)
{
    struct stat s;
    if (fstat((int)h, &s)) return r86_platform_errno(errno);
    r86_platform_stat_info((int)h, "", AT_EMPTY_PATH, &s, out);
    return 0;
}

static struct timespec from_ticks(const uint64_t *t)
{
    if (!t || !*t || *t == UINT64_MAX) return (struct timespec){0, UTIME_OMIT};
    return (struct timespec){(time_t)(*t / UINT64_C(10000000)) - (time_t)11644473600,
                             (long)(*t % UINT64_C(10000000)) * 100};
}

uint32_t r86_platform_set_times(uintptr_t h, const uint64_t *created, const uint64_t *access,
                                const uint64_t *modified)
{
    if (created && *created && *created != UINT64_MAX) return 50;
    struct timespec times[2] = {from_ticks(access), from_ticks(modified)};
    return futimens((int)h, times) == 0 ? 0 : r86_platform_errno(errno);
}
#endif
