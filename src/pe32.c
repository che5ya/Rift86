/* Loader model: mamaich's Win86emu, yact/peldr/peldr.cpp at 71c723f.
 * Map each section from its file offset to its RVA, then locate the entry
 * relative to the image base. This implementation uses a bounded byte array.
 * Format reference: Microsoft PE/COFF, Optional Header and Section Table. */
#include "pe32.h"
#include "pe_imports.h"
#include "file_imports.h"

#include <stdlib.h>
#include <string.h>

enum {
    MAX_SECTIONS = 96,
    SECTION_HEADER_SIZE = 40,
    MAX_IMAGE_SIZE = 64 * 1024 * 1024,
    STACK_BYTES = 64 * 1024
};

typedef struct {
    const uint8_t *table, *directory_table;
    unsigned sections;
    uint32_t directory_count;
    uint32_t headers, file_align, section_align, base, image_size, entry_rva;
    R86PeDirectories dirs;
} Layout;

typedef struct {
    uint32_t rva, virtual_size, file_offset, raw_size, copy_size, flags;
} Section;

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return get16(p) | ((uint32_t)get16(p + 2) << 16);
}

static int fits(size_t limit, size_t start, size_t count)
{
    return start <= limit && count <= limit - start;
}

static int power_of_two(uint32_t n)
{
    return n && !(n & (n - 1));
}

static int valid_alignment(const Layout *layout)
{
    uint32_t sec = layout->section_align;
    uint32_t file = layout->file_align;
    if (!power_of_two(sec) || !power_of_two(file) || sec < file)
        return 0;
    if (sec < 4096)
        return file == sec;
    return file >= 512 && file <= 65536;
}

static R86PeStatus check_layout(const Layout *layout, size_t length, size_t table_end)
{
    if (!valid_alignment(layout) || layout->base % 65536 != 0)
        return R86_PE_LAYOUT;
    if (layout->headers < table_end || layout->headers > length ||
        layout->headers > layout->image_size || layout->headers % layout->file_align)
        return R86_PE_LAYOUT;
    if (layout->image_size > MAX_IMAGE_SIZE || layout->image_size % layout->section_align ||
        (uint64_t)layout->base + layout->image_size + STACK_BYTES > R86_API_CREATE_FILE_W)
        return R86_PE_LAYOUT;
    return R86_PE_OK;
}

static R86PeStatus read_headers(const uint8_t *file, size_t length, Layout *layout)
{
    if (length < 64 || get16(file) != 0x5a4d)
        return R86_PE_HEADER;
    size_t pe = get32(file + 60);
    if (pe < 64 || !fits(length, pe, 24) || get32(file + pe) != 0x4550)
        return R86_PE_HEADER;
    const uint8_t *coff = file + pe + 4;
    uint16_t flags = get16(coff + 18);
    if (get16(coff) != 0x014c || !(flags & 0x0002) || (flags & 0x3000))
        return R86_PE_TARGET;

    size_t opt_size = get16(coff + 16);
    if (opt_size < 96 || !fits(length, pe + 24, opt_size))
        return R86_PE_HEADER;
    const uint8_t *opt = coff + 20;
    uint16_t subsystem = get16(opt + 68);
    if (get16(opt) != 0x010b || (subsystem != 2 && subsystem != 3))
        return R86_PE_TARGET;
    size_t table_offset = pe + 24 + opt_size;
    unsigned count = get16(coff + 2);
    size_t table_size = count * SECTION_HEADER_SIZE;
    if (!count || count > MAX_SECTIONS || !fits(length, table_offset, table_size))
        return R86_PE_HEADER;
    uint32_t dir_count = get32(opt + 92);
    if (dir_count > (opt_size - 96) / 8)
        return R86_PE_HEADER;
    *layout = (Layout){.table = file + table_offset, .sections = count,
                       .directory_table = opt + 96, .directory_count = dir_count,
                       .entry_rva = get32(opt + 16), .base = get32(opt + 28),
                       .section_align = get32(opt + 32), .file_align = get32(opt + 36),
                       .image_size = get32(opt + 56), .headers = get32(opt + 60)};
    return check_layout(layout, length, table_offset + table_size);
}

static Section section_at(const Layout *layout, unsigned index)
{
    const uint8_t *p = layout->table + index * SECTION_HEADER_SIZE;
    Section s = {.virtual_size = get32(p + 8), .rva = get32(p + 12),
                 .raw_size = get32(p + 16), .file_offset = get32(p + 20),
                 .flags = get32(p + 36)};
    if (!s.virtual_size)
        s.virtual_size = s.raw_size;
    s.copy_size = s.raw_size < s.virtual_size ? s.raw_size : s.virtual_size;
    return s;
}

static int valid_section(const Layout *layout, const Section *s, size_t length)
{
    if (s->rva % layout->section_align ||
        !fits(layout->image_size, s->rva, s->virtual_size) ||
        (s->virtual_size && s->rva < layout->headers))
        return 0;
    if (!s->raw_size)
        return 1;
    if (s->file_offset < layout->headers || s->file_offset % layout->file_align ||
        s->raw_size % layout->file_align || !fits(length, s->file_offset, s->raw_size))
        return 0;
    return layout->section_align >= 4096 || s->file_offset == s->rva;
}

static int overlap(uint32_t a, uint32_t a_size, uint32_t b, uint32_t b_size)
{
    if (!a_size || !b_size)
        return 0;
    return a <= b ? b - a < a_size : a - b < b_size;
}

static R86PeStatus inspect_sections(const Layout *layout, size_t length, R86PeImage *image)
{
    for (unsigned i = 0; i < layout->sections; ++i) {
        Section s = section_at(layout, i);
        if (!valid_section(layout, &s, length))
            return R86_PE_SECTION;
        for (unsigned j = 0; j < i; ++j) {
            Section prev = section_at(layout, j);
            if (overlap(s.rva, s.virtual_size, prev.rva, prev.virtual_size) ||
                overlap(s.file_offset, s.raw_size, prev.file_offset, prev.raw_size))
                return R86_PE_OVERLAP;
        }
        if ((s.flags & UINT32_C(0x20000000)) && s.rva <= layout->entry_rva &&
            layout->entry_rva - s.rva < s.copy_size) {
            image->code_rva = s.rva;
            image->code_size = s.copy_size;
        }
    }
    return image->code_size ? R86_PE_OK : R86_PE_ENTRY;
}

/* Microsoft PE Format, ".rsrc Section": a 16-byte directory table header
 * precedes an array of 8-byte entries. Preserve the resource bytes in the
 * mapped section; no lookup of names, subdirectories or leaves is needed.
 * inspect_sections has already checked every section against file and image.
 */
static int valid_resource(const uint8_t *file, const Layout *layout, R86PeRange dir)
{
    if (!dir.rva || dir.size < 16)
        return 0;
    for (unsigned i = 0; i < layout->sections; ++i) {
        Section s = section_at(layout, i);
        if (dir.rva < s.rva || !fits(s.copy_size, dir.rva - s.rva, dir.size))
            continue;
        const uint8_t *root = file + s.file_offset + (dir.rva - s.rva);
        uint32_t entries = (uint32_t)get16(root + 12) + get16(root + 14);
        return entries <= (dir.size - 16) / 8;
    }
    return 0;
}

static R86PeStatus read_directories(const uint8_t *file, Layout *layout, R86PeImportError *error)
{
    for (uint32_t i = 0; i < layout->directory_count; ++i) {
        const uint8_t *dir = layout->directory_table + 8 * i;
        R86PeRange range = {get32(dir), get32(dir + 4)};
        if (!range.rva && !range.size)
            continue;
        switch (i) {
        case 1:  layout->dirs.descriptors = range; break;
        case 12: layout->dirs.iat = range; break;
        case 2:
            if (!valid_resource(file, layout, range))
                return R86_PE_RESOURCE;
            continue;
        default:
            if (error)
                error->directory_index = i;
            return R86_PE_DIRECTORY;
        }
        if (!range.rva || !range.size)
            return R86_PE_IMPORT;
    }
    return R86_PE_OK;
}

static R86PeStatus map_sections(const uint8_t *file, const Layout *layout, R86PeImage *image,
                                R86PeImportError *error)
{
    R86PeRegion regions[MAX_SECTIONS];
    unsigned count = 0;
    memcpy(image->bytes, file, layout->headers);
    for (unsigned i = 0; i < layout->sections; ++i) {
        Section s = section_at(layout, i);
        if (!s.copy_size)
            continue;
        regions[count++] = (R86PeRegion){{s.rva, s.copy_size}, file + s.file_offset,
                                         (s.flags & UINT32_C(0x20000000)) != 0};
        memcpy(image->bytes + s.rva, file + s.file_offset, s.copy_size);
    }
    return r86_pe_bind_imports(&layout->dirs, regions, count, image->bytes, error);
}

R86PeStatus r86_pe_load_ex(const uint8_t *file, size_t length, R86PeImage *out,
                           R86PeImportError *error)
{
    if (error)
        *error = (R86PeImportError){0};
    if (!out)
        return R86_PE_ARGUMENT;
    *out = (R86PeImage){0};
    if (!file)
        return R86_PE_ARGUMENT;
    Layout layout;
    R86PeStatus status = read_headers(file, length, &layout);
    if (status != R86_PE_OK)
        return status;

    R86PeImage image = {.size = (size_t)layout.image_size + STACK_BYTES,
                        .image_size = layout.image_size, .base = layout.base};
    status = inspect_sections(&layout, length, &image);
    if (status != R86_PE_OK)
        return status;
    status = read_directories(file, &layout, error);
    if (status != R86_PE_OK)
        return status;
    image.entry = layout.base + layout.entry_rva;
    image.bytes = calloc(1, image.size);
    if (!image.bytes)
        return R86_PE_NO_MEMORY;
    status = map_sections(file, &layout, &image, error);
    if (status != R86_PE_OK) {
        free(image.bytes);
        return status;
    }
    *out = image;
    return R86_PE_OK;
}

R86PeStatus r86_pe_load(const uint8_t *file, size_t length, R86PeImage *out)
{
    return r86_pe_load_ex(file, length, out, NULL);
}

const char *r86_pe_message(R86PeStatus status)
{
    switch (status) {
    case R86_PE_OK:        return "OK";
    case R86_PE_ARGUMENT:  return "invalid loader argument";
    case R86_PE_HEADER:    return "invalid or truncated PE headers";
    case R86_PE_TARGET:    return "expected a Windows i386 PE32 executable";
    case R86_PE_DIRECTORY: return "unsupported nonempty PE data directory";
    case R86_PE_RESOURCE:  return "invalid PE resource directory";
    case R86_PE_LAYOUT:    return "invalid or oversized PE image layout";
    case R86_PE_SECTION:   return "invalid PE section range or alignment";
    case R86_PE_OVERLAP:   return "overlapping PE sections";
    case R86_PE_ENTRY:     return "entry outside initialized executable section";
    case R86_PE_NO_MEMORY: return "unable to allocate guest memory";
    case R86_PE_IMPORT:    return "invalid or unsupported PE import table";
    case R86_PE_UNRESOLVED: return "unresolved PE import";
    default:               return "unknown PE loader status";
    }
}
