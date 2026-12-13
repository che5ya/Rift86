/* Translate an x86 OPENFILENAMEW into a native, single-file open dialog. */
#include "window_internal.h"
#include "platform_path.h"
#include "pe_bytes.h"

#include <string.h>

enum { OFN32_BYTES = 88, FILTER_UNITS = 4096, FILE_UNITS_LIMIT = 65536 };
static _Thread_local uint32_t dialog_error;

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>
#include <wchar.h>

static int copy_filter(const R86Process *process, uint32_t address, WCHAR *filter, uint32_t *value)
{
    for (unsigned i = 0; i < FILTER_UNITS; ++i) {
        uint32_t va = address + 2 * i;
        const uint8_t *unit = va >= address ? r86_process_span(process, va, 2, 0) : NULL;
        if (!unit) { *value = address; return -1; }
        filter[i] = pe_u16(unit);
        if (i && !filter[i - 1] && !filter[i]) return 1;
    }
    dialog_error = CDERR_INITIALIZATION;
    return 0;
}

static int selected_file(const WCHAR *native, const WCHAR *root, R86GuestPath *guest)
{
    size_t prefix = wcslen(root), length = wcslen(native);
    if (prefix >= length || CompareStringOrdinal(native, (int)prefix, root, (int)prefix, TRUE) != CSTR_EQUAL)
        return 0;
    if (root[prefix - 1] != L'\\' && native[prefix++] != L'\\') return 0;
    for (size_t i = prefix, start = prefix; i <= length; ++i) {
        if (native[i] == L'\\' || !native[i]) {
            if (!r86_file_valid_leaf((const uint16_t *)native + start, i - start)) return 0;
            start = i + 1;
        }
        guest->name[i - prefix] = native[i];
    }
    uint32_t attributes;
    return !r86_platform_attributes(guest, &attributes) && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static int write_selection(uint8_t *record, uint8_t *out, const R86GuestPath *path, DWORD filter_index)
{
    unsigned length = 0, leaf = 0, extension = 0;
    for (; path->name[length]; ++length) {
        if (path->name[length] == '\\') { leaf = length + 1; extension = 0; }
        else if (path->name[length] == '.') extension = length + 1;
    }
    if (length + 4 > pe_u32(record + 32)) { dialog_error = FNERR_BUFFERTOOSMALL; return 0; }
    memcpy(out, "R\0:\0\\\0", 6);
    for (unsigned i = 0; i <= length; ++i) {
        out[6 + 2 * i] = (uint8_t)path->name[i];
        out[7 + 2 * i] = (uint8_t)(path->name[i] >> 8);
    }
    r86_put_u32(record + 24, filter_index);
    r86_put_u32(record + 56, (leaf + 3) | ((extension ? extension + 3 : 0) << 16));
    return 1;
}

static int show_open(const R86Window *owner, uint8_t *record, uint8_t *out, uint32_t *value)
{
    DWORD flags = pe_u32(record + 52);
    const DWORD supported = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_HIDEREADONLY |
                            OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    if ((flags & ~supported) || pe_u32(record + 16) || pe_u32(record + 36) || pe_u32(record + 44) ||
        pe_u32(record + 48) || pe_u32(record + 60) || pe_u32(record + 68) || pe_u32(record + 72) || pe_u16(out)) {
        dialog_error = CDERR_INITIALIZATION;
        return 1;
    }
    WCHAR root[MAX_PATH], native[MAX_PATH] = {0}, filter[FILTER_UNITS];
    DWORD length = GetCurrentDirectoryW(ARRAYSIZE(root), root);
    if (!length || length >= ARRAYSIZE(root)) { dialog_error = CDERR_INITIALIZATION; return 1; }
    uint32_t filter_va = pe_u32(record + 12);
    int read = filter_va ? copy_filter(owner->bridge->process, filter_va, filter, value) : 1;
    if (read < 1) return read < 0 ? -1 : 1;
    OPENFILENAMEW dialog = {.lStructSize = sizeof dialog, .hwndOwner = owner->host.window,
        .lpstrFilter = filter_va ? filter : NULL, .nFilterIndex = pe_u32(record + 24), .lpstrFile = native,
        .nMaxFile = ARRAYSIZE(native), .lpstrInitialDir = root,
        .Flags = (flags & ~OFN_ALLOWMULTISELECT) | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT |
                 OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NODEREFERENCELINKS};
    if (!GetOpenFileNameW(&dialog)) { dialog_error = CommDlgExtendedError(); return 1; }
    R86GuestPath path;
    if (!selected_file(native, root, &path)) { dialog_error = FNERR_INVALIDFILENAME; return 1; }
    *value = write_selection(record, out, &path, dialog.nFilterIndex);
    return 1;
}
#endif

int r86_window_file_dialog(R86WindowBridge *b, const char *name, uint32_t va, uint32_t *argc, uint32_t *value)
{
    if (!strcmp(name, "CommDlgExtendedError")) { *argc = 0; *value = dialog_error; return 1; }
    if (strcmp(name, "GetOpenFileNameW")) return 0;
    dialog_error = 0;
    const uint8_t *args = *argc ? r86_process_span(b->process, va, 4, 0) : NULL;
    if (!args) { *value = va; return -1; }
    *argc = 1;
    uint32_t address = pe_u32(args);
    const uint8_t *header = r86_process_span(b->process, address, 4, 0);
    if (!header) { *value = address; return -1; }
    *value = 0;
    if (pe_u32(header) != OFN32_BYTES) { dialog_error = 1; return 1; } /* CDERR_STRUCTSIZE */
    uint8_t *record = r86_process_span(b->process, address, OFN32_BYTES, 1);
    if (!record) { *value = address; return -1; }
    R86Window *owner = r86_window_lookup(b, pe_u32(record + 4));
    uint32_t units = pe_u32(record + 32), file_va = pe_u32(record + 28);
    if (!owner || !units || units > FILE_UNITS_LIMIT) { dialog_error = 2; return 1; } /* CDERR_INITIALIZATION */
    uint8_t *out = r86_process_span(b->process, file_va, units * 2, 1);
    if (!out) { *value = file_va; return -1; }
#ifdef _WIN32
    return show_open(owner, record, out, value);
#else
    return 1; /* Headless host models cancellation. */
#endif
}
