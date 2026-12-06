/* Win86emu's oleaut32_stub identifies SysAllocStringLen as ordinal 4.
 * Store the Automation BSTR prefix, UTF-16 payload and terminator in guest RAM. */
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

static int allocate(R86BstrBridge *bridge, uint32_t source_va, uint32_t units,
                    uint32_t *value)
{
    const R86PeImage *image = bridge->image;
    uint64_t heap = (uint64_t)image->base + image->image_size;
    uint64_t prefix = (heap + bridge->used + 3) & ~UINT64_C(3);
    uint64_t length = (uint64_t)units * 2;
    uint64_t end = prefix + 4 + length + 2;
    if (end - heap > image->heap_size) {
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
    uint8_t *block = image->bytes + (size_t)(prefix - image->base);
    if (source)
        memmove(block + 4, source, bytes);
    else
        memset(block + 4, 0, bytes);
    for (unsigned i = 0; i < 4; ++i)
        block[i] = (uint8_t)(length >> (8 * i));
    block[4 + bytes] = block[5 + bytes] = 0;
    bridge->used = (uint32_t)(end - heap);
    *value = (uint32_t)prefix + 4;
    return 1;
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
