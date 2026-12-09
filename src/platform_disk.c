#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#endif
#include "platform_disk_internal.h"
#include "platform_host.h"
#include "file_host.h"

#ifdef _WIN32


void r86_disk_release(R86DiskParent *parent)
{
    while (parent->count)
        CloseHandle(parent->dirs[--parent->count]);
}

/* Hold every parent without write/delete sharing. Open reparse points
 * themselves for inspection and never traverse their destinations. */
uint32_t r86_disk_locate(R86DiskParent *p, const R86GuestPath *path)
{
    for (unsigned i = 0; i < R86_PATH_UNITS; ++i) {
        p->path[i] = path->name[i];
        if (!p->path[i]) {
            if (!i) { p->path[0] = L'.'; p->path[1] = 0; }
            break;
        }
        if (p->path[i] != L'\\') continue;
        p->path[i] = 0;
        HANDLE h = CreateFileW(p->path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h == INVALID_HANDLE_VALUE) return GetLastError();
        p->dirs[p->count++] = h;
        BY_HANDLE_FILE_INFORMATION s;
        if (!GetFileInformationByHandle(h, &s)) return GetLastError();
        if ((s.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
            != FILE_ATTRIBUTE_DIRECTORY) return ERROR_ACCESS_DENIED;
        p->path[i] = L'\\';
    }
    return 0;
}

static uint32_t open_disk(const WCHAR *path, R86CreateFile *f)
{
    DWORD how = f->creation;
    if (how == CREATE_ALWAYS) how = OPEN_ALWAYS;
    if (how == TRUNCATE_EXISTING) how = OPEN_EXISTING;
    SetLastError(ERROR_SUCCESS);
    HANDLE h = CreateFileW(path, f->access, f->share, NULL, how,
                           f->attributes | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    DWORD err = GetLastError();
    if (h == INVALID_HANDLE_VALUE) return err;
    f->success_error = how == OPEN_ALWAYS && err == ERROR_ALREADY_EXISTS ? err : 0;
    BY_HANDLE_FILE_INFORMATION s;
    if (!GetFileInformationByHandle(h, &s)) err = GetLastError();
    else if (GetFileType(h) != FILE_TYPE_DISK ||
             (s.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
             ((s.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(f->creation == OPEN_EXISTING &&
               (f->attributes & FILE_FLAG_BACKUP_SEMANTICS))) ||
             (!(s.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
              (f->access & (GENERIC_WRITE | FILE_WRITE_ATTRIBUTES)) && s.nNumberOfLinks != 1))
        err = ERROR_ACCESS_DENIED;
    else if ((f->creation == TRUNCATE_EXISTING || f->creation == CREATE_ALWAYS) && !SetEndOfFile(h))
        err = GetLastError();
    else {
        f->handle = (uintptr_t)h;
        return 0;
    }
    CloseHandle(h);
    return err;
}

uint32_t r86_platform_open_dir(const R86GuestPath *path, uintptr_t *out)
{
    R86DiskParent p = {0};
    uint32_t err = r86_disk_locate(&p, path);
    if (!err) {
        HANDLE h = CreateFileW(p.path, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                               NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS |
                               FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h == INVALID_HANDLE_VALUE) err = GetLastError();
        else {
            BY_HANDLE_FILE_INFORMATION info;
            if (!GetFileInformationByHandle(h, &info)) err = GetLastError();
            else if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                     (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) err = ERROR_ACCESS_DENIED;
            if (err) CloseHandle(h);
            else *out = (uintptr_t)h;
        }
    }
    r86_disk_release(&p);
    return err;
}

uint32_t r86_platform_open(const R86GuestPath *path, R86CreateFile *file)
{
    R86DiskParent p = {0};
    uint32_t err = r86_disk_locate(&p, path);
    if (!err) err = open_disk(p.path, file);
    r86_disk_release(&p);
    return err;
}

uint32_t r86_platform_attributes(const R86GuestPath *path, uint32_t *out)
{
    R86DiskParent p = {0};
    uint32_t err = r86_disk_locate(&p, path);
    if (!err) {
        DWORD attr = GetFileAttributesW(p.path);
        if (attr == INVALID_FILE_ATTRIBUTES) err = GetLastError();
        else if (attr & FILE_ATTRIBUTE_REPARSE_POINT) err = ERROR_ACCESS_DENIED;
        else *out = attr;
    }
    r86_disk_release(&p);
    return err;
}

static uint64_t filetime(FILETIME value)
{
    return ((uint64_t)value.dwHighDateTime << 32) | value.dwLowDateTime;
}

uint32_t r86_platform_attributes_ex(const R86GuestPath *path, R86FileInfo *out)
{
    R86DiskParent p = {0};
    WIN32_FILE_ATTRIBUTE_DATA data;
    uint32_t error = r86_disk_locate(&p, path);
    if (!error) {
        if (!GetFileAttributesExW(p.path, GetFileExInfoStandard, &data)) error = GetLastError();
        else if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) error = ERROR_ACCESS_DENIED;
        else *out = (R86FileInfo){.attributes = data.dwFileAttributes, .created = filetime(data.ftCreationTime),
            .accessed = filetime(data.ftLastAccessTime), .modified = filetime(data.ftLastWriteTime),
            .size = ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow};
    }
    r86_disk_release(&p);
    return error;
}

uint32_t r86_platform_long_name(const R86GuestPath *path, R86GuestPath *out)
{
    if (!path->name[0]) { out->name[0] = 0; return 0; }
    R86DiskParent parent = {0};
    uint32_t error = r86_disk_locate(&parent, path);
    if (!error) {
        DWORD attrs = GetFileAttributesW(parent.path);
        if (attrs == INVALID_FILE_ATTRIBUTES) error = GetLastError();
        else if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) error = ERROR_ACCESS_DENIED;
        else {
            DWORD n = GetLongPathNameW(parent.path, (WCHAR *)out->name, R86_PATH_UNITS);
            if (!n) error = GetLastError();
            else if (n >= R86_PATH_UNITS) error = ERROR_FILENAME_EXCED_RANGE;
        }
    }
    r86_disk_release(&parent);
    return error;
}

uint32_t r86_platform_mkdir(const R86GuestPath *path)
{
    R86DiskParent p = {0};
    uint32_t err = r86_disk_locate(&p, path);
    if (!err && !CreateDirectoryW(p.path, NULL)) err = GetLastError();
    r86_disk_release(&p);
    return err;
}
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>


void r86_disk_release(R86DiskParent *p)
{
    if (p->dir != AT_FDCWD) close(p->dir);
}

uint32_t r86_disk_locate(R86DiskParent *p, const R86GuestPath *path)
{
    p->dir = AT_FDCWD;
    uint16_t segment[R86_PATH_UNITS];
    const uint16_t *src = path->name;
    for (;;) {
        unsigned n = 0;
        while (*src && *src != '\\') segment[n++] = *src++;
        if (!n) segment[n++] = '.';
        segment[n] = 0;
        r86_host_encode_path(segment, p->leaf);
        if (!*src) return 0;
        int next = openat(p->dir, p->leaf, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) return r86_platform_errno(errno);
        r86_disk_release(p);
        p->dir = next;
        ++src;
    }
}

static uint32_t open_disk(R86DiskParent *p, R86CreateFile *f)
{
    bool read = (f->access & UINT32_C(0x80000000)) != 0;
    bool write = (f->access & UINT32_C(0x40000000)) != 0;
    int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | (write ? (read ? O_RDWR : O_WRONLY) : O_RDONLY);
    int fd = -1;
    if (f->creation == 1 || f->creation == 2 || f->creation == 4) {
        fd = openat(p->dir, p->leaf, flags | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            if (errno != EEXIST || f->creation == 1) return r86_platform_errno(errno);
            f->success_error = 183;
        }
    }
    if (fd < 0) fd = openat(p->dir, p->leaf, flags);
    if (fd < 0) return r86_platform_errno(errno);
    struct stat s;
    uint32_t err = 0;
    if (fstat(fd, &s)) err = r86_platform_errno(errno);
    else if (S_ISDIR(s.st_mode) && !(f->creation == 3 && (f->attributes & 0x02000000u))) err = 5;
    else if (!S_ISDIR(s.st_mode) && (!S_ISREG(s.st_mode) ||
             ((write || (f->access & 0x100u)) && s.st_nlink != 1))) err = 5;
    else if ((f->creation == 2 || f->creation == 5) && ftruncate(fd, 0))
        err = r86_platform_errno(errno);
    if (err) close(fd);
    else f->handle = (uintptr_t)fd;
    return err;
}

uint32_t r86_platform_open_dir(const R86GuestPath *path, uintptr_t *out)
{
    R86DiskParent p;
    uint32_t err = r86_disk_locate(&p, path);
    if (!err) {
        int fd = openat(p.dir, p.leaf, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) err = r86_platform_errno(errno);
        else *out = (uintptr_t)fd;
    }
    r86_disk_release(&p);
    return err;
}

uint32_t r86_platform_open(const R86GuestPath *path, R86CreateFile *file)
{
    R86DiskParent p;
    uint32_t err = r86_disk_locate(&p, path);
    if (!err) err = open_disk(&p, file);
    r86_disk_release(&p);
    return err;
}

uint32_t r86_platform_attributes(const R86GuestPath *path, uint32_t *out)
{
    R86DiskParent p;
    struct stat s;
    uint32_t err = r86_disk_locate(&p, path);
    if (!err) {
        if (fstatat(p.dir, p.leaf, &s, AT_SYMLINK_NOFOLLOW)) err = r86_platform_errno(errno);
        else if (!S_ISREG(s.st_mode) && !S_ISDIR(s.st_mode)) err = 5;
        else *out = (S_ISDIR(s.st_mode) ? 0x10u : 0x20u) | ((s.st_mode & 0222) ? 0u : 1u);
    }
    r86_disk_release(&p);
    return err;
}

uint32_t r86_platform_attributes_ex(const R86GuestPath *path, R86FileInfo *out)
{
    R86DiskParent p;
    struct stat data;
    uint32_t error = r86_disk_locate(&p, path);
    if (!error) {
        if (fstatat(p.dir, p.leaf, &data, AT_SYMLINK_NOFOLLOW)) error = r86_platform_errno(errno);
        else if (!S_ISREG(data.st_mode) && !S_ISDIR(data.st_mode)) error = 5;
        else {
            r86_platform_stat_info(p.dir, p.leaf, AT_SYMLINK_NOFOLLOW, &data, out);
            if (S_ISDIR(data.st_mode)) out->size = 0;
        }
    }
    r86_disk_release(&p);
    return error;
}

uint32_t r86_platform_long_name(const R86GuestPath *path, R86GuestPath *out)
{
    uint32_t attrs;
    uint32_t error = r86_platform_attributes(path, &attrs);
    if (!error) *out = *path; /* The Linux mount does not generate DOS aliases. */
    return error;
}

uint32_t r86_platform_mkdir(const R86GuestPath *path)
{
    R86DiskParent p;
    uint32_t err = r86_disk_locate(&p, path);
    if (!err && mkdirat(p.dir, p.leaf, 0700)) err = errno == EEXIST ? 183 : r86_platform_errno(errno);
    r86_disk_release(&p);
    return err;
}
#endif
