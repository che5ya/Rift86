/* Win86emu's oleaut32_stub identifies VariantCopy as a two-argument stdcall
 * at ordinal 10. Marshal the 32-bit VARIANTARG in guest memory. */
#include "variant_bridge.h"
#include "pe_bytes.h"

#include <string.h>

enum { VARIANT32_SIZE = 16, VT_EMPTY = 0, VT_I4 = 3, VT_ILLEGAL = 0xffff };

static uint8_t *span(const R86PeImage *image, uint32_t address, size_t length)
{
    if (!address || address < image->base)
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

static int type_failure(R86VariantBridge *bridge, const char *operand, uint16_t type,
                        uint32_t *value)
{
    if (type == VT_ILLEGAL) {
        *value = UINT32_C(0x80020008); /* DISP_E_BADVARTYPE */
        return 1;
    }
    bridge->unsupported_operand = operand;
    bridge->unsupported_type = type;
    return 0;
}

static int variant_copy(R86VariantBridge *bridge, uint32_t dest_va, uint32_t src_va,
                        uint32_t *value)
{
    const R86PeImage *image = bridge->image;
    const uint8_t *src = span(image, src_va, VARIANT32_SIZE);
    if (!src)
        return fault(value, src_va);
    uint8_t *dest = span(image, dest_va, VARIANT32_SIZE);
    uint64_t code_start = (uint64_t)image->base + image->code_rva;
    if (!dest || (image->code_size && (uint64_t)dest_va + VARIANT32_SIZE > code_start &&
                  dest_va < code_start + image->code_size))
        return fault(value, dest_va);

    uint16_t src_type = pe_u16(src), dest_type = pe_u16(dest);
    if (src_type != VT_EMPTY && src_type != VT_I4)
        return type_failure(bridge, "source", src_type, value);
    if (dest_type != VT_EMPTY && dest_type != VT_I4)
        return type_failure(bridge, "destination", dest_type, value);
    /* Neither supported type owns storage. Copy the complete x86 VARIANT,
     * including its inline value. memmove also covers self-copy. */
    memmove(dest, src, VARIANT32_SIZE);
    *value = 0; /* S_OK */
    return 1;
}

int r86_variant_copy(R86VariantBridge *bridge, uint32_t args_va,
                     uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = span(bridge->image, args_va, 8);
    if (*argc < 2 || !args)
        return fault(value, args_va);
    *argc = 2;
    return variant_copy(bridge, pe_u32(args), pe_u32(args + 4), value);
}
