/* SHLWAPI path routines used by Notepad2. Keep UTF-16 code units intact
 * across both Linux (32-bit wchar_t) and Windows (16-bit wchar_t). */
#include "process_shell.h"
#include "process_shell_string.h"
#include "pe_bytes.h"

#include <string.h>
#include <wchar.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#endif

enum { SHELL_REMOVE, SHELL_FILENAME, SHELL_RELATIVE, SHELL_CANON, SHELL_APPEND, SHELL_UNC, SHELL_EXTENSION, SHELL_DRIVE, SHELL_ROOT,
       SHELL_UNQUOTE, SHELL_QUOTE, SHELL_RENAME_EXTENSION, SHELL_STRIP_ROOT, SHELL_NETWORK,
       SHELL_PREFIX, SHELL_COMMON, SHELL_UNEXPAND, SHELL_RELATIVE_TO, PATH_CAP = 260 };

static const struct { const char *name; unsigned argc; } exports[] = {
    [SHELL_REMOVE] = {"PathRemoveFileSpecW", 1}, [SHELL_FILENAME] = {"PathFindFileNameW", 1},
    [SHELL_RELATIVE] = {"PathIsRelativeW", 1}, [SHELL_CANON] = {"PathCanonicalizeW", 2},
    [SHELL_APPEND] = {"PathAppendW", 2}, [SHELL_UNC] = {"PathIsUNCW", 1},
    [SHELL_EXTENSION] = {"PathFindExtensionW", 1}, [SHELL_DRIVE] = {"PathGetDriveNumberW", 1},
    [SHELL_ROOT] = {"PathIsRootW", 1}, [SHELL_UNQUOTE] = {"PathUnquoteSpacesW", 1},
    [SHELL_QUOTE] = {"PathQuoteSpacesW", 1},
    [SHELL_RENAME_EXTENSION] = {"PathRenameExtensionW", 2},
    [SHELL_STRIP_ROOT] = {"PathStripToRootW", 1}, [SHELL_NETWORK] = {"PathIsNetworkPathW", 1},
    [SHELL_PREFIX] = {"PathIsPrefixW", 2},
    [SHELL_COMMON] = {"PathCommonPrefixW", 3}, [SHELL_UNEXPAND] = {"PathUnExpandEnvStringsW", 3},
    [SHELL_RELATIVE_TO] = {"PathRelativePathToW", 5}
};

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static int network_path(const wchar_t *path)
{
    /* Guest drive letters have no network drive mappings. */
    if (path[0] != L'\\' || path[1] != L'\\' || !path[2]) return 0;
    if (path[2] == L'.' && path[3] == L'\\') return 0;
    if (path[2] != L'?' || path[3] != L'\\') return 1;
    return (path[4] == L'U' || path[4] == L'u') &&
           (path[5] == L'N' || path[5] == L'n') &&
           (path[6] == L'C' || path[6] == L'c') && path[7] == L'\\';
}

static int read_path(R86Process *p, uint32_t va, wchar_t *copy, uint32_t *value)
{
    for (unsigned i = 0; i < PATH_CAP; ++i) {
        uint64_t at = (uint64_t)va + 2*i;
        const uint8_t *unit = at <= UINT32_MAX ? r86_process_span(p, (uint32_t)at, 2, 0) : NULL;
        if (!unit)
            return fault(value, (uint32_t)at);
        copy[i] = pe_u16(unit);
        if (!copy[i])
            return 1;
    }
    *value = 0;
    return 0; /* Input exceeds the documented MAX_PATH buffer. */
}

static int write_path(R86Process *p, uint32_t va, const wchar_t *text, uint32_t *value)
{
    size_t count = wcslen(text) + 1;
    uint8_t *out = r86_process_span(p, va, 2 * count, 1);
    if (!out)
        return fault(value, va);
    for (size_t i = 0; i < count; ++i) {
        out[2*i] = (uint8_t)text[i];
        out[2*i+1] = (uint8_t)(text[i] >> 8);
    }
    return 1;
}

#ifndef _WIN32
static int drive(const wchar_t *s)
{
    wchar_t c = s[0];
    if (c >= L'a' && c <= L'z') c -= L'a' - L'A';
    return (c >= L'A' && c <= L'Z' && s[1] == L':') ? (int)(c - L'A') : -1;
}

static size_t root_length(const wchar_t *s)
{
    if (!s[0]) return 0;
    if (s[0] != L'\\') return drive(s) >= 0 ? (s[2] == L'\\' ? 3 : 2) : 0;
    if (s[1] != L'\\') return 1;
    const wchar_t *server = wcschr(s + 2, L'\\');
    const wchar_t *share = server ? wcschr(server + 1, L'\\') : NULL;
    return share ? (size_t)(share - s) : wcslen(s);
}

static size_t filename(const wchar_t *s)
{
    size_t start = 0;
    for (size_t i = 0; s[i]; ++i) {
        if ((s[i] == L'\\' || s[i] == L'/' || s[i] == L':') &&
            s[i+1] && s[i+1] != L'\\' && s[i+1] != L'/')
            start = i + 1;
    }
    return start;
}

static size_t extension(const wchar_t *s)
{
    size_t i, dot = 0;
    for (i = 0; s[i]; ++i) {
        if (s[i] == L'\\' || s[i] == L' ') dot = 0;
        else if (s[i] == L'.') dot = i + 1;
    }
    return dot ? dot - 1 : i;
}

static int canonicalize(wchar_t *out, const wchar_t *in)
{
    size_t floor = root_length(in), n = floor;
    wmemcpy(out, in, floor);
    if (!in[0]) { wcscpy(out, L"\\"); return 1; }
    for (size_t i = floor; in[i];) {
        while (in[i] == L'\\') ++i;
        size_t start = i;
        while (in[i] && in[i] != L'\\') ++i;
        size_t len = i - start;
        if (!len || (len == 1 && in[start] == L'.')) continue;
        if (len == 2 && in[start] == L'.' && in[start+1] == L'.') {
            while (n > floor && out[n-1] != L'\\') --n;
            if (n > floor) --n;
            continue;
        }
        if (n && out[n-1] != L'\\' && out[n-1] != L':') out[n++] = L'\\';
        wmemcpy(out + n, in + start, len);
        n += len;
    }
    if (n == 2 && drive(out) >= 0) out[n++] = L'\\';
    else if (n && out[n-1] != L'\\' && in[wcslen(in)-1] == L'\\') out[n++] = L'\\';
    out[n] = 0;
    return 1;
}

static uint32_t path_call(unsigned op, wchar_t *s, const wchar_t *arg, uint32_t va)
{
    size_t n = wcslen(s), len, floor = root_length(s);
    switch (op) {
    case SHELL_FILENAME: return va + (uint32_t)(2 * filename(s));
    case SHELL_EXTENSION: return va + (uint32_t)(2 * extension(s));
    case SHELL_DRIVE: return (uint32_t)drive(s);
    case SHELL_RELATIVE: return s[0] != L'\\' && (s[0] == 0 || s[1] != L':');
    case SHELL_UNC: return s[0] == L'\\' && s[1] == L'\\';
    case SHELL_ROOT: return floor && floor == n && s[n-1] != L':';
    case SHELL_STRIP_ROOT:
        s[floor] = 0;
        return floor && s[floor-1] != L':';
    case SHELL_REMOVE:
        if (n <= floor) return 0;
        while (n > floor && s[n-1] != L'\\') --n;
        if (n > floor) --n;
        s[n] = 0; return 1;
    case SHELL_QUOTE:
        wmemmove(s+1, s, n);
        s[0] = s[n+1] = L'"'; s[n+2] = 0;
        return 0; /* void */
    case SHELL_UNQUOTE:
        if (n >= 2 && s[0] == L'"' && s[n-1] == L'"') {
            wmemmove(s, s+1, n-2); s[n-2] = 0;
        }
        return 0; /* void */
    case SHELL_RENAME_EXTENSION:
        n = extension(s); len = wcslen(arg);
        if (n + len >= PATH_CAP) return 0;
        wcscpy(s+n, arg); return 1;
    case SHELL_CANON: return canonicalize(s, arg);
    default: {
        wchar_t combined[PATH_CAP];
        if (arg[0] == L'\\' && arg[1] == L'\\') n = 0;
        else while (*arg == L'\\') ++arg;
        if (drive(arg) >= 0) n = 0;
        size_t insert = n && s[n-1] != L'\\' && *arg;
        if (n + insert + wcslen(arg) >= PATH_CAP) return 0;
        wmemcpy(combined, s, n);
        if (insert) combined[n++] = L'\\';
        wcscpy(combined + n, arg);
        return canonicalize(s, combined);
    }
    }
}
#else
/* Paths passed to SHLWAPI are independent, bounded host buffers. Convert
 * interior pointers back to offsets in the guest's original UTF-16 string. */
static uint32_t path_call(unsigned op, wchar_t *s, const wchar_t *arg, uint32_t va)
{
    switch (op) {
    case SHELL_FILENAME: return va + (uint32_t)(2 * (PathFindFileNameW(s) - s));
    case SHELL_EXTENSION: return va + (uint32_t)(2 * (PathFindExtensionW(s) - s));
    case SHELL_DRIVE: return (uint32_t)PathGetDriveNumberW(s);
    case SHELL_RELATIVE: return PathIsRelativeW(s) != 0;
    case SHELL_UNC: return PathIsUNCW(s) != 0;
    case SHELL_ROOT: return PathIsRootW(s) != 0;
    case SHELL_STRIP_ROOT: return PathStripToRootW(s) != 0;
    case SHELL_REMOVE: return PathRemoveFileSpecW(s) != 0;
    case SHELL_QUOTE: PathQuoteSpacesW(s); return 0;
    case SHELL_UNQUOTE: PathUnquoteSpacesW(s); return 0;
    case SHELL_RENAME_EXTENSION: return PathRenameExtensionW(s, arg) != 0;
    case SHELL_CANON: return PathCanonicalizeW(s, arg) != 0;
    default: return PathAppendW(s, arg) != 0;
    }
}
#endif

#ifndef _WIN32
static wchar_t ascii_fold(wchar_t c)
{
    return c >= L'A' && c <= L'Z' ? c + (L'a' - L'A') : c;
}

static unsigned common_prefix(const wchar_t *a, const wchar_t *b)
{
    unsigned i = 0, count = 0;
    while (a[i] && ascii_fold(a[i]) == ascii_fold(b[i])) {
        if (a[i] == L'\\') count = i;
        ++i;
    }
    if ((!a[i] && (!b[i] || b[i] == L'\\')) || (!b[i] && a[i] == L'\\')) count = i;
    if (count == 2 && a[1] == L':' && a[2] == L'\\' && b[2] == L'\\') count = 3;
    return count;
}
#endif

static int path_prefix(R86Process *p, unsigned op, const uint8_t *frame, uint32_t *value)
{
    wchar_t a[PATH_CAP] = {0}, b[PATH_CAP] = {0}, out[PATH_CAP] = {0};
    unsigned a_va = pe_u32(frame), b_va = pe_u32(frame + 4);
    if (op == SHELL_UNEXPAND) { *value = 0; return 1; } /* Empty guest environment. */
    if (op == SHELL_RELATIVE_TO) {
        a_va = pe_u32(frame + 4);
        b_va = pe_u32(frame + 12);
    }
    int read = read_path(p, a_va, a, value);
    if (read > 0) read = read_path(p, b_va, b, value);
    if (read != 1) return read < 0 ? -1 : 1;
#ifdef _WIN32
    if (op == SHELL_PREFIX) { *value = PathIsPrefixW(a, b) != 0; return 1; }
    if (op == SHELL_COMMON) *value = (uint32_t)PathCommonPrefixW(a, b, out);
    else *value = PathRelativePathToW(out, a, pe_u32(frame + 8), b, pe_u32(frame + 16)) != 0;
#else
    unsigned common = common_prefix(a, b);
    if (op == SHELL_PREFIX) { *value = common == wcslen(a); return 1; }
    if (op == SHELL_COMMON) {
        wmemcpy(out, a, common);
        *value = common;
    } else {
        /* Use the known path when the lexical relative form would need a
         * parent segment. The application falls back to the absolute path. */
        size_t length = wcslen(a);
        *value = 0;
        if (!common || common != length || !(pe_u32(frame + 8) & 0x10)) return 1;
        const wchar_t *tail = b + common;
        if (*tail == L'\\') ++tail;
        out[0] = L'.';
        if (*tail && wcslen(tail) < PATH_CAP - 2) {
            out[1] = L'\\';
            wcscpy(out + 2, tail);
        } else if (*tail) return 1;
        *value = 1;
    }
#endif
    uint32_t dest = op == SHELL_COMMON ? pe_u32(frame + 8) : pe_u32(frame);
    return *value && dest ? write_path(p, dest, out, value) : 1;
}

static unsigned find_path(const char *name)
{
    unsigned i = 0;
    while (i < sizeof exports / sizeof exports[0] && strcmp(name, exports[i].name)) ++i;
    return i;
}

int r86_shell_supported(const char *name)
{
    return find_path(name) < sizeof exports / sizeof exports[0] || r86_shell_string_supported(name);
}

int r86_shell_dispatch(R86Process *p, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value)
{
    unsigned op = find_path(name);
    if (op == sizeof exports / sizeof exports[0])
        return r86_shell_string_dispatch(p, name, args_va, argc, value);
    unsigned words = exports[op].argc;
    const uint8_t *frame = r86_process_span(p, args_va, 4 * words, 0);
    if (*argc < words || !frame)
        return fault(value, args_va);
    *argc = words;
    if (op >= SHELL_PREFIX) return path_prefix(p, op, frame, value);
    uint32_t va = pe_u32(frame);
    if (!va && (op == SHELL_RELATIVE || op == SHELL_NETWORK)) {
        *value = op == SHELL_RELATIVE;
        return 1;
    }
    wchar_t path[PATH_CAP] = {0}, other[PATH_CAP] = {0};
    int read = op == SHELL_CANON ? 1 : read_path(p, va, path, value);
    if (read > 0 && words == 2)
        read = read_path(p, pe_u32(frame+4), other, value);
    if (read <= 0) return read < 0 ? -1 : 1;
    if (op == SHELL_NETWORK) { *value = (uint32_t)network_path(path); return 1; }
    if (op == SHELL_QUOTE && (!wcschr(path, L' ') || wcslen(path) + 2 >= PATH_CAP)) {
        *value = 0;
        return 1;
    }
    if (op == SHELL_UNQUOTE) {
        size_t length = wcslen(path);
        if (length < 2 || path[0] != L'"' || path[length-1] != L'"') { *value = 0; return 1; }
    }
    if (op == SHELL_STRIP_ROOT) {
        size_t original_length = wcslen(path);
        *value = path_call(op, path, other, va);
        /* Paths without a root can be shortened even when the API returns FALSE. */
        return wcslen(path) == original_length ? 1 : write_path(p, va, path, value);
    }
    *value = path_call(op, path, other, va);
    if ((op == SHELL_REMOVE || op == SHELL_APPEND || op == SHELL_CANON || op == SHELL_RENAME_EXTENSION) && *value)
        return write_path(p, va, path, value);
    if (op == SHELL_UNQUOTE || op == SHELL_QUOTE)
        return write_path(p, va, path, value);
    return 1;
}
