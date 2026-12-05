/* Win86emu's PeLdrFixupModule walks page blocks containing 16-bit
 * type/offset pairs (peldr.cpp, 71c723f). Microsoft PE/COFF, ".reloc
 * Section": HIGHLOW applies the 32-bit base delta, ABSOLUTE is padding.
 * Rift86 maps at the preferred guest base, so the delta is always zero.
 */
#include "pe_reloc.h"
#include "pe_bytes.h"

#include <stdlib.h>

static int by_rva(const void *left, const void *right)
{
    const R86PeRange *a = left, *b = right;
    return (a->rva > b->rva) - (a->rva < b->rva);
}

/* Join contiguous mapped bytes, including adjacent sections. A DWORD may
 * straddle them; only holes in the guest mapping make the span invalid.
 * The mapper verified that disjoint ranges end within the bounded image. */
static size_t mapped_spans(R86PeRange *ranges, size_t count)
{
    qsort(ranges, count, sizeof *ranges, by_rva);
    size_t kept = 0;
    for (size_t i = 0; i < count; ++i) {
        R86PeRange next = ranges[i];
        if (kept && next.rva - ranges[kept - 1].rva == ranges[kept - 1].size)
            ranges[kept - 1].size += next.size;
        else
            ranges[kept++] = next;
    }
    return kept;
}

/* Last range starting at or before the target. HIGHLOW is a DWORD even
 * when its address is unaligned or the word crosses a 4-KiB page boundary. */
static int contains_word(const R86PeRange *ranges, size_t count, uint32_t rva)
{
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (ranges[mid].rva <= rva)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (!lo)
        return 0;
    R86PeRange region = ranges[lo - 1];
    return region.size >= 4 && rva - region.rva <= region.size - 4;
}

R86PeStatus r86_pe_check_relocations(const uint8_t *bytes, size_t size, uint32_t image_size,
                                     R86PeRange *ranges, size_t count)
{
    count = mapped_spans(ranges, count);
    for (size_t pos = 0; pos < size;) {
        if (pos % 4 || size - pos < 8)
            return R86_PE_RELOCATION;
        const uint8_t *block = bytes + pos;
        uint32_t page = pe_u32(block);
        size_t length = pe_u32(block + 4);
        if (page % 4096 || page >= image_size || length < 8 || length % 2 || length > size - pos)
            return R86_PE_RELOCATION;
        for (size_t i = 8; i < length; i += 2) {
            unsigned entry = pe_u16(block + i);
            unsigned type = entry >> 12;
            if (type == 0)
                continue;
            if (type != 3)
                return R86_PE_RELOCATION_TYPE;
            if (!contains_word(ranges, count, page + (entry & 0xfff)))
                return R86_PE_RELOCATION;
        }
        pos += length;
    }
    return R86_PE_OK;
}
