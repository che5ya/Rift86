#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "file_host.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

int r86_host_create(const uint16_t *name, uintptr_t *out)
{
    WCHAR path[R86_LEAF_UNITS + 1];
    size_t i = 0;
    do {
        path[i] = name[i];
    } while (name[i++] != 0);
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    if (GetFileType(h) != FILE_TYPE_DISK) {
        CloseHandle(h);
        return 0;
    }
    *out = (uintptr_t)h;
    return 1;
}

int r86_host_write(uintptr_t handle, const uint8_t *bytes, uint32_t size, uint32_t *written)
{
    DWORD count = 0;
    BOOL ok = WriteFile((HANDLE)handle, bytes, size, &count, NULL);
    *written = count;
    return ok != 0;
}

int r86_host_close(uintptr_t handle)
{
    return CloseHandle((HANDLE)handle) != 0;
}

#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

/* The bridge has already checked UTF-16 surrogate pairing. Each code unit
 * needs at most three UTF-8 bytes, or four bytes per surrogate pair. */
void r86_host_encode_path(const uint16_t *name, char *out)
{
    while (*name) {
        uint32_t c = *name++;
        if (c < 0x80) {
            *out++ = (char)c;
            continue;
        }
        if (c < 0x800) {
            *out++ = (char)(0xc0 | (c >> 6));
        } else if (c >= 0xd800 && c <= 0xdbff) {
            c = 0x10000 + ((c - 0xd800) << 10) + (*name++ - 0xdc00);
            *out++ = (char)(0xf0 | (c >> 18));
            *out++ = (char)(0x80 | ((c >> 12) & 0x3f));
            *out++ = (char)(0x80 | ((c >> 6) & 0x3f));
        } else {
            *out++ = (char)(0xe0 | (c >> 12));
            *out++ = (char)(0x80 | ((c >> 6) & 0x3f));
        }
        *out++ = (char)(0x80 | (c & 0x3f));
    }
    *out = 0;
}

int r86_host_create(const uint16_t *name, uintptr_t *out)
{
    char path[3 * R86_LEAF_UNITS + 1];
    r86_host_encode_path(name, path);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return 0;
    *out = (uintptr_t)fd;
    return 1;
}

int r86_host_write(uintptr_t handle, const uint8_t *bytes, uint32_t size, uint32_t *written)
{
    ssize_t n;
    do {
        n = write((int)handle, bytes, size);
    } while (n < 0 && errno == EINTR);
    if (n < 0)
        return 0;
    *written = (uint32_t)n;
    return 1;
}

int r86_host_close(uintptr_t handle)
{
    return close((int)handle) == 0;
}

#endif
