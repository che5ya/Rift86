/* Win86emu's oleaut32_stub identifies SysAllocString and SysAllocStringLen
 * as ordinals 2 and 4. Store the Automation BSTR in guest RAM. */
#include "bstr_bridge.h"
#include "pe_bytes.h"

#include <string.h>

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

/* Offset of the next DWORD-aligned prefix in the guest BSTR arena. */
static uint32_t next_prefix(const R86BstrBridge *bridge)
{
    uint32_t address = bridge->image->base + bridge->image->image_size + bridge->used;
    return bridge->used + ((0u - address) & 3u);
}

static int allocate(R86BstrBridge *bridge, uint32_t source_va, uint32_t units,
                    uint32_t *value)
{
    const R86PeImage *image = bridge->image;
    uint32_t prefix = next_prefix(bridge);
    uint64_t length = (uint64_t)units * 2;
    uint64_t end = prefix + 4 + length + 2;
    if (end > image->heap_size) {
        *value = 0;
        return 1;
    }

    /* A fitting allocation also fits size_t and a 32-bit BSTR length.
     * Preflight the source before changing the cursor or any guest byte. */
    size_t bytes = (size_t)length;
    const uint8_t *source = NULL;
    if (source_va && bytes) {
        source = span(image, source_va, bytes);
        if (!source)
            return fault(value, source_va);
    }
    uint32_t block_rva = image->image_size + prefix;
    uint8_t *block = image->bytes + block_rva;
    if (source)
        memmove(block + 4, source, bytes);
    else
        memset(block + 4, 0, bytes);
    for (unsigned i = 0; i < 4; ++i)
        block[i] = (uint8_t)(length >> (8 * i));
    block[4 + bytes] = block[5 + bytes] = 0;
    bridge->used = (uint32_t)end;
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
    uint32_t empty_end = next_prefix(bridge) + 6;
    for (uint32_t bytes = 0; empty_end + bytes <= image->heap_size; bytes += 2) {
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
