/* Microsoft PE Format, ".tls Section": PE32 directory fields are VAs.
 * The static image index can live in writable, zero-filled section storage. */
#include "pe_tls.h"
#include "pe_bytes.h"

static const R86PeRegion *section_at(const R86PeRegion *regions, unsigned count, uint32_t rva)
{
    for (unsigned i = 0; i < count; ++i) {
        const R86PeRegion *section = regions + i;
        if (rva >= section->range.rva && rva - section->range.rva < section->virtual_size)
            return section;
    }
    return NULL;
}

static uint32_t initialized_bytes(const R86PeRegion *section, uint32_t rva)
{
    if (!section || rva - section->range.rva >= section->range.size) return 0;
    return section->range.size - (rva - section->range.rva);
}

static int read_callbacks(R86PeImage *image, const R86PeRegion *sections,
                          unsigned count, uint32_t va)
{
    if (!va) return 1;
    if (va < image->base || va % 4) return 0;
    uint32_t rva = va - image->base;
    const R86PeRegion *section = section_at(sections, count, rva);
    uint32_t available = initialized_bytes(section, rva) / 4;
    for (unsigned i = 0; i < available && i <= R86_PE_TLS_MAX_CALLBACKS; ++i) {
        uint32_t proc = pe_u32(image->bytes + rva + i * 4);
        if (!proc) return 1;
        if (i == R86_PE_TLS_MAX_CALLBACKS || proc < image->base + image->code_rva ||
            proc - image->base - image->code_rva >= image->code_size) return 0;
        image->tls.callbacks[image->tls.callback_count++] = proc;
    }
    return 0;
}

static int read_template(R86PeImage *image, const R86PeRegion *sections, unsigned count,
                         uint32_t start, uint32_t end)
{
    if (start == end)
        return !start || (start >= image->base && start - image->base <= image->image_size);
    if (start < image->base || end < start) return 0;
    uint32_t rva = start - image->base;
    const R86PeRegion *section = section_at(sections, count, rva);
    if (end - start > initialized_bytes(section, rva)) return 0;
    image->tls.template_rva = rva;
    image->tls.template_size = end - start;
    return 1;
}

R86PeStatus r86_pe_load_tls(R86PeRange dir, const R86PeRegion *sections,
                            unsigned count, R86PeImage *image)
{
    if (!dir.size) return R86_PE_OK;
    const uint8_t *bytes = image->bytes + dir.rva;
    uint32_t index = pe_u32(bytes + 8);
    if (index < image->base || index % 4) return R86_PE_TLS;
    uint32_t rva = index - image->base;
    const R86PeRegion *section = section_at(sections, count, rva);
    if (!section || !section->writable || section->executable ||
        section->virtual_size - (rva - section->range.rva) < 4) return R86_PE_TLS;
    if (!read_template(image, sections, count, pe_u32(bytes), pe_u32(bytes + 4)))
        return R86_PE_TLS;

    uint32_t flags = pe_u32(bytes + 20);
    unsigned align_code = (flags >> 20) & 15;
    if ((flags & ~UINT32_C(0x00f00000)) || align_code == 15) return R86_PE_TLS;
    image->tls.alignment = align_code ? 1u << (align_code - 1) : 16;
    image->tls.zero_fill = pe_u32(bytes + 16);
    if ((uint64_t)image->tls.template_size + image->tls.zero_fill + image->tls.alignment >
        image->process_size) return R86_PE_TLS;

    image->tls.index_rva = rva;
    return read_callbacks(image, sections, count, pe_u32(bytes + 12)) ? R86_PE_OK : R86_PE_TLS;
}
