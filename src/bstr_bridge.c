/* Win86emu's oleaut32_stub identifies SysAllocString, SysAllocStringLen and
 * SysFreeString as ordinals 2, 4 and 6. Only BSTR bytes live in guest RAM. */
#include "bstr_bridge.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>

struct R86BstrBlock {
    uint32_t prefix, end; /* Offsets in the arena, end exclusive. */
    R86BstrBlock *next;
};

typedef struct {
    R86BstrBlock *previous;
    uint32_t prefix, size;
} Gap;

static const uint8_t *span(const R86PeImage *image, uint32_t address, size_t length)
{
    if (address < image->base)
        return NULL;
    size_t offset = address - image->base;
    if (offset >= image->size || length > image->size - offset)
        return NULL;
    return image->bytes + offset;
}

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

/* Return the first gap large enough, or the largest if none fits. Removing a
 * live record joins the space on either side without reading guest memory. */
static Gap find_gap(R86BstrBridge *bridge, uint32_t required)
{
    const R86PeImage *image = bridge->image;
    uint32_t heap = image->base + image->image_size;
    Gap largest = {0};
    R86BstrBlock *previous = bridge->before_gap;
    for (;;) {
        R86BstrBlock *next = previous ? previous->next : bridge->live;
        uint32_t start = previous ? previous->end : 0;
        start += (0u - (heap + start)) & 3u; /* DWORD-aligned BSTR prefix. */
        uint32_t end = next ? next->prefix : image->heap_size;
        Gap gap = {previous, start, end > start ? end - start : 0};
        if (gap.size >= required)
            return gap;
        if (gap.size > largest.size)
            largest = gap;
        if (!next)
            return largest;
        if (gap.size < 6 && previous == bridge->before_gap)
            bridge->before_gap = next;
        previous = next;
    }
}

static int allocate(R86BstrBridge *bridge, uint32_t source_va, uint32_t units,
                    uint32_t *value)
{
    const R86PeImage *image = bridge->image;
    uint64_t length = (uint64_t)units * 2;
    *value = 0;
    if (length + 6 > image->heap_size)
        return 1;
    uint32_t needed = (uint32_t)length + 6;
    Gap gap = find_gap(bridge, needed);
    if (gap.size < needed)
        return 1;

    /* A fitting allocation also fits size_t and a 32-bit BSTR length.
     * Preflight both the source and host record before writing guest bytes. */
    size_t bytes = (size_t)length;
    const uint8_t *source = NULL;
    if (source_va && bytes) {
        source = span(image, source_va, bytes);
        if (!source)
            return fault(value, source_va);
    }
    R86BstrBlock *record = malloc(sizeof *record);
    if (!record)
        return 1;
    R86BstrBlock **link = gap.previous ? &gap.previous->next : &bridge->live;
    *record = (R86BstrBlock){gap.prefix, gap.prefix + needed, *link};
    *link = record;
    if (gap.previous == bridge->before_gap)
        bridge->before_gap = record;

    uint32_t block_rva = image->image_size + gap.prefix;
    uint8_t *block = image->bytes + block_rva;
    if (source)
        memmove(block + 4, source, bytes);
    else
        memset(block + 4, 0, bytes);
    for (unsigned i = 0; i < 4; ++i)
        block[i] = (uint8_t)(length >> (8 * i));
    block[4 + bytes] = block[5 + bytes] = 0;
    *value = image->base + block_rva + 4;
    return 1;
}

int r86_sys_alloc_string(R86BstrBridge *bridge, uint32_t args_va,
                         uint32_t *argc, uint32_t *value)
{
    const R86PeImage *image = bridge->image;
    const uint8_t *args = span(image, args_va, 4);
    if (!*argc || !args)
        return fault(value, args_va);
    *argc = 1;
    *value = 0;
    uint32_t source = pe_u32(args);
    if (!source)
        return 1;

    /* Include the four-byte prefix and terminating unit in the space needed.
     * Once the string cannot fit, no further source reads are necessary. */
    uint32_t capacity = find_gap(bridge, UINT32_MAX).size;
    for (uint32_t bytes = 0; 6 + bytes <= capacity; bytes += 2) {
        uint32_t at = source + bytes;
        const uint8_t *unit = span(image, at, 2);
        if (!unit)
            return fault(value, at);
        if (!pe_u16(unit))
            return allocate(bridge, source, bytes / 2, value);
    }
    return 1; /* Out of BSTR space. */
}

int r86_sys_alloc_string_len(R86BstrBridge *bridge, uint32_t args_va,
                             uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = span(bridge->image, args_va, 8);
    if (*argc < 2 || !args)
        return fault(value, args_va);
    *argc = 2;
    return allocate(bridge, pe_u32(args), pe_u32(args + 4), value);
}

static R86BstrBlock **find_string(R86BstrBridge *bridge, uint32_t address)
{
    const R86PeImage *image = bridge->image;
    uint32_t heap = image->base + image->image_size;
    R86BstrBlock **link = &bridge->live;
    while (*link && heap + (*link)->prefix + 4 < address)
        link = &(*link)->next;
    return *link && heap + (*link)->prefix + 4 == address ? link : NULL;
}

int r86_bstr_length(R86BstrBridge *bridge, uint32_t address, uint32_t *units)
{
    *units = 0;
    if (!address)
        return 1;
    R86BstrBlock **link = find_string(bridge, address);
    if (!link)
        return 0;
    const R86BstrBlock *block = *link;
    uint32_t bytes = block->end - block->prefix - 6;
    /* BSTR metadata is owned by the allocator. Reject a modified prefix before
     * it can control how much guest memory a variant copy reads. */
    if (pe_u32(bridge->image->bytes + (address - bridge->image->base) - 4) != bytes)
        return 0;
    *units = bytes / 2;
    return 1;
}

int r86_bstr_clone(R86BstrBridge *bridge, uint32_t address, uint32_t *copy)
{
    uint32_t units;
    *copy = 0;
    if (!r86_bstr_length(bridge, address, &units))
        return -1;
    return address ? allocate(bridge, address, units, copy) : 1;
}

int r86_bstr_release(R86BstrBridge *bridge, uint32_t address)
{
    if (!address)
        return 1;
    R86BstrBlock **link = find_string(bridge, address);
    if (!link)
        return 0;
    R86BstrBlock *block = *link;
    *link = block->next;
    bridge->before_gap = NULL;
    free(block);
    return 1;
}

int r86_sys_string_len(R86BstrBridge *bridge, uint32_t args_va,
                       uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = span(bridge->image, args_va, 4);
    if (!*argc || !args)
        return fault(value, args_va);
    *argc = 1;
    uint32_t address = pe_u32(args);
    return r86_bstr_length(bridge, address, value) ? 1 : fault(value, address);
}

int r86_sys_free_string(R86BstrBridge *bridge, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = span(bridge->image, args_va, 4);
    if (!*argc || !args)
        return fault(value, args_va);
    *argc = 1;
    *value = 0; /* SysFreeString is void; callers ignore EAX. */
    uint32_t address = pe_u32(args);
    return r86_bstr_release(bridge, address) ? 1 : fault(value, address);
}

void r86_bstr_bridge_close(R86BstrBridge *bridge)
{
    while (bridge->live) {
        R86BstrBlock *next = bridge->live->next;
        free(bridge->live);
        bridge->live = next;
    }
    bridge->before_gap = NULL;
}
