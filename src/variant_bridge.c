/* Win86emu's oleaut32_stub identifies the x86 stdcall signatures. All values
 * and BSTR storage here belong to the guest's 32-bit Automation environment. */
#include "variant_bridge.h"
#include "pe_bytes.h"

#include <string.h>

enum { VARIANT32_SIZE = 16, VT_BSTR = 8, VT_ILLEGAL = 0xffff };

static uint8_t *span(const R86PeImage *image, uint32_t address, size_t length)
{
    if (!address || address < image->base)
        return NULL;
    size_t offset = address - image->base;
    if (offset >= image->size || length > image->size - offset)
        return NULL;
    return image->bytes + offset;
}

static uint8_t *destination(const R86PeImage *image, uint32_t address)
{
    uint64_t code_start = (uint64_t)image->base + image->code_rva;
    if (image->code_size && (uint64_t)address + VARIANT32_SIZE > code_start &&
        address < code_start + image->code_size)
        return NULL;
    return span(image, address, VARIANT32_SIZE);
}

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static int supported(uint16_t type)
{
    /* EMPTY, NULL, I2, I4, R4, R8, CY, DATE, BSTR, ERROR, BOOL,
     * DECIMAL, and the signed and unsigned integer types from I1 to UINT. */
    return type <= VT_BSTR || type == 10 || type == 11 || type == 14 ||
           (type >= 16 && type <= 23);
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

int r86_variant_clear(R86VariantBridge *bridge, uint32_t args_va,
                      uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = span(bridge->image, args_va, 4);
    bridge->unsupported_api = "VariantClear";
    bridge->unsupported_operand = NULL;
    if (!*argc || !args)
        return fault(value, args_va);
    *argc = 1;
    uint32_t address = pe_u32(args);
    if (!address) {
        *value = UINT32_C(0x80070057); /* E_INVALIDARG */
        return 1;
    }
    uint8_t *dest = destination(bridge->image, address);
    if (!dest)
        return fault(value, address);
    uint16_t type = pe_u16(dest);
    if (!supported(type))
        return type_failure(bridge, "destination", type, value);
    if (type == VT_BSTR && !r86_bstr_release(bridge->bstr, pe_u32(dest + 8)))
        return fault(value, pe_u32(dest + 8));
    dest[0] = dest[1] = 0; /* VT_EMPTY; the old value union is unspecified. */
    *value = 0; /* S_OK */
    return 1;
}

static int copy_value(R86BstrBridge *bridge, uint8_t *dest, const uint8_t *src,
                      uint32_t *value)
{
    uint8_t saved[VARIANT32_SIZE];
    memcpy(saved, src, sizeof saved);
    uint32_t old = pe_u16(dest) == VT_BSTR ? pe_u32(dest + 8) : 0;
    uint32_t new_bstr = 0;
    if (pe_u16(saved) == VT_BSTR) {
        uint32_t original = pe_u32(saved + 8);
        if (r86_bstr_clone(bridge, original, &new_bstr) < 0)
            return fault(value, original);
        if (original && !new_bstr) {
            *value = UINT32_C(0x8007000e); /* E_OUTOFMEMORY */
            return 1;
        }
        for (unsigned i = 0; i < 4; ++i)
            saved[8 + i] = (uint8_t)(new_bstr >> (8 * i));
        /* Two distinct guest VARIANTs may already point to the same storage.
         * The source retains that live allocation after the destination gets
         * its own deep copy. */
        if (old == original)
            old = 0;
    }
    if (old && !r86_bstr_release(bridge, old)) {
        r86_bstr_release(bridge, new_bstr);
        return fault(value, old);
    }
    memcpy(dest, saved, sizeof saved);
    *value = 0;
    return 1;
}

int r86_variant_copy(R86VariantBridge *bridge, uint32_t args_va,
                     uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = span(bridge->image, args_va, 8);
    bridge->unsupported_api = "VariantCopy";
    bridge->unsupported_operand = NULL;
    if (*argc < 2 || !args)
        return fault(value, args_va);
    *argc = 2;
    uint32_t src_va = pe_u32(args + 4), dest_va = pe_u32(args);
    const uint8_t *src = span(bridge->image, src_va, VARIANT32_SIZE);
    if (!src)
        return fault(value, src_va);
    uint8_t *dest = destination(bridge->image, dest_va);
    if (!dest)
        return fault(value, dest_va);
    if (!supported(pe_u16(src)))
        return type_failure(bridge, "source", pe_u16(src), value);
    if (!supported(pe_u16(dest)))
        return type_failure(bridge, "destination", pe_u16(dest), value);
    if (src == dest) {
        *value = 0;
        return 1;
    }
    return copy_value(bridge->bstr, dest, src, value);
}
