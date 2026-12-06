/* Win86emu's USER32 wrapper marks LoadStringW as a resource-module call
 * with four stdcall arguments. Use the guest module's PE32 string table. */
#include "process_resource.h"
#include "pe_resources.h"
#include "pe_bytes.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

typedef struct R86LoadedResource {
    R86PeResource resource;
    struct R86LoadedResource *next;
    int loaded;
} R86LoadedResource;

static uint16_t ui_language(void)
{
#ifdef _WIN32
    return GetThreadUILanguage();
#else
    return 0x0409;  /* Portable guest UI language (en-US). */
#endif
}

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static int resource_id(R86PlatformBridge *b, uint32_t va, uint16_t *id, uint32_t *fault_va)
{
    if (va <= UINT16_MAX) { *id = (uint16_t)va; return 1; }
    /* Win32 also accepts decimal ID strings such as L"#256". */
    uint32_t n = 0;
    for (unsigned i = 0; i <= 6; ++i) {
        const uint8_t *s = r86_process_span(b->process, va, 2, 0);
        if (!s) return fault(fault_va, va);
        uint16_t c = pe_u16(s);
        if (i == 0) { if (c != '#') return 0; }
        else if (!c && i > 1) { *id = (uint16_t)n; return 1; }
        else if (c < '0' || c > '9' || (n = n * 10 + c - '0') > UINT16_MAX)
            return 0;
        va += 2;
    }
    return 0;
}

static int find_resource(R86PlatformBridge *b, const uint8_t *args, uint32_t *value)
{
    uint16_t type, name;
    int status = resource_id(b, pe_u32(args + 8), &type, value);
    if (status < 0) return status;
    if (!status) { b->last_error = 1813; return 1; }
    status = resource_id(b, pe_u32(args + 4), &name, value);
    if (status < 0) return status;
    if (!status) { b->last_error = 1814; return 1; }
    R86PeResource found;
    uint32_t err = r86_pe_resource(b->image, type, name, ui_language(), &found);
    if (err) { b->last_error = err; return 1; }
    R86LoadedResource *r = b->resources;
    while (r && r->resource.entry_rva != found.entry_rva) r = r->next;
    if (!r) {
        r = calloc(1, sizeof *r);
        if (!r) { b->last_error = 8; return 1; }
        r->next = b->resources;
        b->resources = r;
    }
    r->resource = found;
    *value = b->image->base + found.entry_rva;
    return 1;
}

static int load_string(R86PlatformBridge *b, const uint8_t *args, uint32_t *value)
{
    const R86PeImage *image = b->image;
    uint32_t id = pe_u32(args + 4);
    uint32_t dest = pe_u32(args + 8), capacity = pe_u32(args + 12);
    *value = 0;
    if (id > UINT16_MAX || capacity > INT32_MAX || !dest) return 1;

    R86PeResource block;
    uint32_t err = r86_pe_resource(image, 6, (uint16_t)(1 + id / 16), ui_language(), &block);
    if (err) { b->last_error = err; return 1; }
    uint32_t rva, units;
    if (!r86_pe_resource_string(image, &block, id % 16, &rva, &units)) {
        b->last_error = 1812;
        return 1;
    }
    if (!capacity) {
        uint8_t *ptr = r86_process_span(b->process, dest, 4, 1);
        if (!ptr) return fault(value, dest);
        r86_put_u32(ptr, image->base + rva);
    } else {
        if (units >= capacity) units = capacity - 1;
        uint8_t *out = r86_process_span(b->process, dest, 2u * (units + 1), 1);
        if (!out) return fault(value, dest);
        memmove(out, image->bytes + rva, 2 * units);
        out[units * 2] = out[units * 2 + 1] = 0;
    }
    *value = units;
    return 1;
}

int r86_resource_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                          uint32_t *argc, uint32_t *value)
{
    unsigned words;
    if (!strcmp(name, "LoadStringW")) words = 4;
    else if (!strcmp(name, "FindResourceW")) words = 3;
    else if (!strcmp(name, "LoadResource") || !strcmp(name, "SizeofResource")) words = 2;
    else if (!strcmp(name, "LockResource")) words = 1;
    else return 0;
    if (*argc < words) return fault(value, args_va);
    const uint8_t *args = r86_process_span(bridge->process, args_va, 4 * words, 0);
    if (!args) return fault(value, args_va);
    *argc = words;
    *value = 0;
    uint32_t first = pe_u32(args), base = bridge->image->base;
    if (words > 1 && first && first != base) { bridge->last_error = 126; return 1; }
    if (words == 4) return load_string(bridge, args, value);
    if (words == 3) return find_resource(bridge, args, value);
    uint32_t handle = words == 1 ? first : pe_u32(args + 4);
    for (R86LoadedResource *r = bridge->resources; r; r = r->next) {
        uint32_t data = base + r->resource.data_rva;
        if (words == 1) {
            if (r->loaded && handle == data) { *value = data; return 1; }
        } else if (handle == base + r->resource.entry_rva) {
            if (!strcmp(name, "SizeofResource")) *value = r->resource.size;
            else { r->loaded = 1; *value = data; }
            return 1;
        }
    }
    bridge->last_error = 1812;
    return 1;
}

void r86_resource_close(R86PlatformBridge *bridge)
{
    while (bridge->resources) {
        R86LoadedResource *r = bridge->resources;
        bridge->resources = r->next;
        free(r);
    }
}
