#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "platform_disk_internal.h"
#include "platform_host.h"
#include <stdbool.h>

#ifdef _WIN32
static uint32_t metadata(const R86DiskParent *p, DWORD access, HANDLE *out,
                         BY_HANDLE_FILE_INFORMATION *info)
{
    HANDLE h = CreateFileW(p->path, access | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD err = 0;
    if (!GetFileInformationByHandle(h, info)) err = GetLastError();
    else if ((info->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
             (!(info->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && info->nNumberOfLinks != 1))
        err = ERROR_ACCESS_DENIED;
    if (err) CloseHandle(h);
    else *out = h;
    return err;
}

static uint32_t remove_item(const R86DiskParent *p, bool directory)
{
    HANDLE h;
    BY_HANDLE_FILE_INFORMATION info;
    DWORD err = metadata(p, DELETE, &h, &info);
    if (err) return err;
    if (((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != directory)
        err = ERROR_ACCESS_DENIED;
    else {
        FILE_DISPOSITION_INFO del = {.DeleteFile = TRUE};
        if (!SetFileInformationByHandle(h, FileDispositionInfo, &del, sizeof del)) err = GetLastError();
    }
    CloseHandle(h);
    return err;
}

static uint32_t set_attrs(const R86DiskParent *p, uint32_t attributes)
{
    HANDLE h;
    BY_HANDLE_FILE_INFORMATION i;
    DWORD err = metadata(p, FILE_WRITE_ATTRIBUTES, &h, &i);
    if (err) return err;
    FILE_BASIC_INFO info = {0};
    info.FileAttributes = attributes ? attributes : FILE_ATTRIBUTE_NORMAL;
    if (!SetFileInformationByHandle(h, FileBasicInfo, &info, sizeof info)) err = GetLastError();
    CloseHandle(h);
    return err;
}

static uint32_t move_item(const R86DiskParent *from, const R86DiskParent *to, uint32_t flags)
{
    /* Only a same-volume rename is exposed. Never hand a guest callback or
     * allow Windows to copy across a reparse point or volume boundary. */
    HANDLE h;
    BY_HANDLE_FILE_INFORMATION info;
    DWORD err = metadata(from, DELETE, &h, &info);
    if (err) return err;
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) err = ERROR_ACCESS_DENIED;
    DWORD attrs = GetFileAttributesW(to->path);
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        err = ERROR_ACCESS_DENIED;
    if (!err && !MoveFileExW(from->path, to->path, flags & (MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)))
        err = GetLastError();
    CloseHandle(h);
    return err;
}
#else
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static uint32_t metadata(const R86DiskParent *p, struct stat *s)
{
    if (fstatat(p->dir, p->leaf, s, AT_SYMLINK_NOFOLLOW)) return r86_platform_errno(errno);
    if (!S_ISDIR(s->st_mode) && !(S_ISREG(s->st_mode) && s->st_nlink == 1)) return 5;
    return 0;
}

static uint32_t remove_item(const R86DiskParent *p, bool directory)
{
    struct stat s;
    uint32_t err = metadata(p, &s);
    if (err) return err;
    if (directory != (S_ISDIR(s.st_mode) != 0) || (!directory && !(s.st_mode & 0222))) return 5;
    if (unlinkat(p->dir, p->leaf, directory ? AT_REMOVEDIR : 0)) return r86_platform_errno(errno);
    return 0;
}

static uint32_t set_attrs(const R86DiskParent *p, uint32_t attrs)
{
    /* POSIX supports the DOS read-only bit through write permissions. Archive,
     * normal and directory bits are derived from the file type in this model. */
    if (attrs & ~(0x01u | 0x10u | 0x20u | 0x80u)) return 50;
    int fd = openat(p->dir, p->leaf, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return r86_platform_errno(errno);
    struct stat s;
    uint32_t err = 0;
    if (fstat(fd, &s)) err = r86_platform_errno(errno);
    else if (!S_ISDIR(s.st_mode) && !(S_ISREG(s.st_mode) && s.st_nlink == 1)) err = 5;
    else if (fchmod(fd, (attrs & 1) ? (s.st_mode & ~(mode_t)0222) : (s.st_mode | S_IWUSR)))
        err = r86_platform_errno(errno);
    close(fd);
    return err;
}

static uint32_t move_item(const R86DiskParent *from, const R86DiskParent *to, uint32_t flags)
{
    struct stat s;
    uint32_t err = metadata(from, &s);
    if (err) return err;
    if (!S_ISREG(s.st_mode)) return 5;
    err = metadata(to, &s);
    if (err && err != 2) return err;
    if (!err && (!S_ISREG(s.st_mode) || !(s.st_mode & 0222))) return 5;
    if (renameat2(from->dir, from->leaf, to->dir, to->leaf, (flags & 1) ? 0 : RENAME_NOREPLACE))
        return errno == EEXIST ? 183 : r86_platform_errno(errno);
    return 0;
}
#endif

uint32_t r86_disk_move(const R86GuestPath *from, const R86GuestPath *to, uint32_t flags)
{
    if (!from->name[0] || !to->name[0]) return 5;
    if (flags & ~UINT32_C(11)) return 87;
#ifndef _WIN32
    if (flags & 8) return 50; /* No write-through rename on this host. */
#endif
    R86DiskParent a = {0}, b = {0};
    uint32_t err = r86_disk_locate(&a, from);
    if (!err) {
        err = r86_disk_locate(&b, to);
        if (!err) err = move_item(&a, &b, flags);
        r86_disk_release(&b);
    }
    r86_disk_release(&a);
    return err;
}

uint32_t r86_disk_remove(const R86GuestPath *path, bool directory)
{
    if (!path->name[0]) return 5;
    R86DiskParent parent = {0};
    uint32_t err = r86_disk_locate(&parent, path);
    if (!err) err = remove_item(&parent, directory);
    r86_disk_release(&parent);
    return err;
}

uint32_t r86_disk_set_attributes(const R86GuestPath *path, uint32_t attributes)
{
    if (!path->name[0]) return 5;
    R86DiskParent parent = {0};
    uint32_t err = r86_disk_locate(&parent, path);
    if (!err) err = set_attrs(&parent, attributes & ~(uint32_t)0x10); /* DIRECTORY is set by OS. */
    r86_disk_release(&parent);
    return err;
}
