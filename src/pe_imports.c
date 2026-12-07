/* The descriptor/lookup/IAT walk follows mamaich's Win86emu
 * PeLdrProcessModuleImports (71c723f, yact/peldr/peldr.cpp). All reads here
 * use immutable, validated file-backed sections. Bind guest API identifiers,
 * never process addresses. See Microsoft PE Format, "Import Section". */
#include "pe_imports.h"
#include "file_imports.h"
#include "import_catalog.h"
#include "oleaut_imports.h"
#include "window_imports.h"

#include <stdio.h>
#include <string.h>

enum { MAX_DESCRIPTORS = 256, MAX_THUNKS = 4096, DESCRIPTOR_SIZE = 20 };

typedef struct {
    const uint8_t *p;
    uint32_t size;
    int executable;
} View;

typedef struct {
    const R86PeDirectories *dirs;
    const R86PeRegion *regions;
    unsigned count;
    R86PeImage *image;
    R86PeImportError *error;
    unsigned thunks;
    uint32_t crt_base;
    R86PeRange written[MAX_DESCRIPTORS];
    unsigned tables;
    int executable_iat_prefix;
} Imports;

static uint32_t dword(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_dword(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(value >> (8 * i));
}

static View at(const Imports *imports, uint32_t rva)
{
    for (unsigned i = 0; i < imports->count; ++i) {
        const R86PeRegion *r = imports->regions + i;
        if (rva >= r->range.rva && rva - r->range.rva < r->range.size) {
            uint32_t offset = rva - r->range.rva;
            return (View){r->original + offset, r->range.size - offset, r->executable};
        }
    }
    return (View){0};
}

static const char *import_name(View view, unsigned skip)
{
    if (skip >= view.size)
        return NULL;
    const char *name = (const char *)view.p + skip;
    size_t n = view.size - skip;
    if (n > sizeof(((R86PeImportError *)0)->symbol))
        n = sizeof(((R86PeImportError *)0)->symbol);
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (!c)
            return i ? name : NULL;
        if (c < 32 || c > 126)
            return NULL;
    }
    return NULL;
}

typedef struct {
    const char *name;
    uint32_t id;
    uint16_t ordinal; /* Zero for exports that Rift86 binds only by name. */
} ApiExport;

static const ApiExport kernel32[] = {
    {"CreateFileW", R86_API_CREATE_FILE_W, 0}, {"WriteFile", R86_API_WRITE_FILE, 0},
    {"CloseHandle", R86_API_CLOSE_HANDLE, 0}, {NULL, 0, 0}
};

static const ApiExport user32[] = {
    {"RegisterClassW", R86_API_REGISTER_CLASS_W, 0},
    {"CreateWindowExW", R86_API_CREATE_WINDOW_EX_W, 0},
    {"SendMessageW", R86_API_SEND_MESSAGE_W, 0},
    {"DestroyWindow", R86_API_DESTROY_WINDOW, 0},
    {"UnregisterClassW", R86_API_UNREGISTER_CLASS_W, 0}, {NULL, 0, 0}
};

static const ApiExport oleaut32[] = {
    {"SysAllocString", R86_API_SYS_ALLOC_STRING, 2},
    {"SysAllocStringLen", R86_API_SYS_ALLOC_STRING_LEN, 4},
    {"SysFreeString", R86_API_SYS_FREE_STRING, 6},
    {"SysStringLen", R86_API_SYS_STRING_LEN, 7},
    {"VariantClear", R86_API_VARIANT_CLEAR, 9},
    {"VariantCopy", R86_API_VARIANT_COPY, 10}, {NULL, 0, 0}
};

static const ApiExport *dll_exports(const char *dll)
{
    if (r86_same_dll(dll, "kernel32.dll")) return kernel32;
    if (r86_same_dll(dll, "user32.dll")) return user32;
    if (r86_same_dll(dll, "oleaut32.dll")) return oleaut32;
    return NULL;
}

static R86PeStatus unresolved(const Imports *imports, const char *dll, const char *symbol)
{
    if (imports->error) {
        snprintf(imports->error->dll, sizeof imports->error->dll, "%s", dll);
        snprintf(imports->error->symbol, sizeof imports->error->symbol, "%s", symbol);
    }
    return R86_PE_UNRESOLVED;
}

static R86PeStatus resolve(const Imports *imports, const char *dll, uint32_t lookup, uint32_t *id)
{
    const char *name = NULL;
    unsigned ordinal = 0;
    if (lookup & UINT32_C(0x80000000)) {
        if (lookup & UINT32_C(0x7fff0000))
            return R86_PE_IMPORT;
        ordinal = lookup & 0xffff;
    } else {
        name = import_name(at(imports, lookup), 2); /* Two-byte hint, then ASCII. */
        if (!name)
            return R86_PE_IMPORT;
    }
    char symbol[16];
    if (!name) snprintf(symbol, sizeof symbol, "#%u", ordinal);
    if (imports->crt_base && (!name || name[0] != '#')) {
        *id = r86_process_import(dll, name ? name : symbol, imports->crt_base);
        if (*id) return R86_PE_OK;
    }
    const ApiExport *api = dll_exports(dll);
    for (; api && api->name; ++api) {
        if (name ? strcmp(api->name, name) == 0 : ordinal && ordinal == api->ordinal) {
            *id = api->id;
            return R86_PE_OK;
        }
    }
    if (name)
        return unresolved(imports, dll, name);
    return unresolved(imports, dll, symbol);
}

static int record_iat(Imports *imports, uint32_t rva, uint32_t size)
{
    const R86PeImage *image = imports->image;
    if (image->cfg_slot) {
        uint32_t slot = image->cfg_slot - image->base;
        if (rva < slot + 4 && slot < rva + size) return 0;
    }
    for (unsigned i = 0; i < imports->tables; ++i) {
        R86PeRange previous = imports->written[i];
        if (rva < previous.rva + previous.size && previous.rva < rva + size)
            return 0;
    }
    imports->written[imports->tables++] = (R86PeRange){rva, size};
    return 1;
}

static uint32_t iat_capacity(const Imports *imports, uint32_t iat_rva, View iat)
{
    if (iat.executable && !imports->executable_iat_prefix)
        return 0;
    R86PeRange dir = imports->dirs->iat;
    if (!dir.size)
        return iat.size;
    if (iat_rva < dir.rva || iat_rva - dir.rva >= dir.size)
        return 0;
    uint32_t left = dir.size - (iat_rva - dir.rva);
    return left < iat.size ? left : iat.size;
}

static R86PeStatus bind_thunks(Imports *imports, const uint8_t *desc)
{
    uint32_t iat_rva = dword(desc + 16), int_rva = dword(desc);
    const char *dll = import_name(at(imports, dword(desc + 12)), 0);
    if (!dll || (iat_rva | int_rva) % 4)
        return R86_PE_IMPORT;
    View lookup = at(imports, int_rva ? int_rva : iat_rva);
    View iat = at(imports, iat_rva);
    uint32_t limit = iat_capacity(imports, iat_rva, iat);
    if (lookup.size < limit)
        limit = lookup.size;
    for (uint32_t off = 0; limit - off >= 4; off += 4) {
        uint32_t thunk = dword(lookup.p + off);
        if (!thunk) {
            if (dword(iat.p + off) || !record_iat(imports, iat_rva, off + 4))
                return R86_PE_IMPORT;
            if (dll_exports(dll) || (imports->crt_base && off)) return R86_PE_OK;
            return unresolved(imports, dll, "");
        }
        if (++imports->thunks > MAX_THUNKS)
            return R86_PE_IMPORT;
        uint32_t id;
        R86PeStatus status = resolve(imports, dll, thunk, &id);
        if (status != R86_PE_OK)
            return status;
        if (imports->image->cfg_slot) r86_import_target_add(&imports->image->cfg_imports, id);
        put_dword(imports->image->bytes + iat_rva + off, id);
    }
    return R86_PE_IMPORT;
}

R86PeStatus r86_pe_bind_imports(const R86PeDirectories *dirs, const R86PeRegion *regions,
                                unsigned count, R86PeImage *image, R86PeImportError *error)
{
    if (!dirs->descriptors.size)
        return dirs->iat.size ? R86_PE_IMPORT : R86_PE_OK;
    Imports imports = {.dirs = dirs, .regions = regions, .count = count, .image = image,
                       .crt_base = image->process_size ? image->base + image->process_rva : 0,
                       .error = error};
    /* A linker can merge its import data into .text. Only the declared IAT
     * prefix preceding the entry may be patched in an executable section.
     * Lookups always read the original file; guest stores still protect .text. */
    imports.executable_iat_prefix = dirs->iat.rva == image->code_rva &&
        dirs->iat.size <= image->entry - image->base - image->code_rva;
    View desc = at(&imports, dirs->descriptors.rva);
    if (dirs->descriptors.size > desc.size || dirs->iat.size > at(&imports, dirs->iat.rva).size)
        return R86_PE_IMPORT;
    const uint8_t end[DESCRIPTOR_SIZE] = {0};
    for (uint32_t off = 0; dirs->descriptors.size - off >= DESCRIPTOR_SIZE; off += DESCRIPTOR_SIZE) {
        const uint8_t *entry = desc.p + off;
        if (memcmp(entry, end, sizeof end) == 0) {
            image->import_count = imports.thunks;
            return R86_PE_OK;
        }
        if (imports.tables == MAX_DESCRIPTORS)
            return R86_PE_IMPORT;
        R86PeStatus status = bind_thunks(&imports, entry);
        if (status != R86_PE_OK)
            return status;
    }
    return R86_PE_IMPORT;
}
