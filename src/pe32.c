/* Loader model: mamaich's Win86emu, yact/peldr/peldr.cpp at 71c723f.
 * Map each section from its file offset to its RVA, then locate the entry
 * relative to the image base. This implementation uses a bounded byte array.
 * Format reference: Microsoft PE/COFF, Optional Header and Section Table. */
#include "pe32.h"
#include "pe_bytes.h"
#include "pe_imports.h"
#include "pe_reloc.h"
#include "pe_config.h"
#include "pe_tls.h"
#include "file_imports.h"
#include "import_catalog.h"

#include <stdlib.h>
#include <string.h>

enum {
    MAX_SECTIONS = 96,
    SECTION_HEADER_SIZE = 40,
    MAX_IMAGE_SIZE = 64 * 1024 * 1024,
    STACK_BYTES = 64 * 1024,
    MAX_HEAP_BYTES = 64 * 1024
};

typedef struct {
    const uint8_t *table, *directory_table;
    unsigned sections;
    uint32_t directory_count;
    uint32_t headers, file_align, section_align, base, image_size, entry_rva;
    R86PeDirectories dirs;
    uint16_t flags, subsystem;
    R86PeRange mapped[MAX_SECTIONS + 1];
    unsigned mapped_count;
} Layout;

typedef struct {
    uint32_t rva, virtual_size, file_offset, raw_size, copy_size, flags;
} Section;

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
    if (length < 64 || pe_u16(file) != 0x5a4d)
        return R86_PE_HEADER;
    size_t pe = pe_u32(file + 60);
    if (pe < 64 || !fits(length, pe, 24) || pe_u32(file + pe) != 0x4550)
        return R86_PE_HEADER;
    const uint8_t *coff = file + pe + 4;
    uint16_t flags = pe_u16(coff + 18);
    if (pe_u16(coff) != 0x014c || !(flags & 0x0002) || (flags & 0x3000))
        return R86_PE_TARGET;

    size_t opt_size = pe_u16(coff + 16);
    if (opt_size < 96 || !fits(length, pe + 24, opt_size))
        return R86_PE_HEADER;
    const uint8_t *opt = coff + 20;
    uint16_t subsystem = pe_u16(opt + 68);
    if (pe_u16(opt) != 0x010b || (subsystem != R86_PE_SUBSYSTEM_GUI && subsystem != R86_PE_SUBSYSTEM_CONSOLE))
        return R86_PE_TARGET;
    size_t table_offset = pe + 24 + opt_size;
    unsigned count = pe_u16(coff + 2);
    size_t table_size = count * SECTION_HEADER_SIZE;
    if (!count || count > MAX_SECTIONS || !fits(length, table_offset, table_size))
        return R86_PE_HEADER;
    uint32_t dir_count = pe_u32(opt + 92);
    if (dir_count > (opt_size - 96) / 8)
        return R86_PE_HEADER;
    *layout = (Layout){.table = file + table_offset, .sections = count, .flags = flags, .subsystem = subsystem,
                       .directory_table = opt + 96, .directory_count = dir_count,
                       .entry_rva = pe_u32(opt + 16), .base = pe_u32(opt + 28),
                       .section_align = pe_u32(opt + 32), .file_align = pe_u32(opt + 36),
                       .image_size = pe_u32(opt + 56), .headers = pe_u32(opt + 60)};
    return check_layout(layout, length, table_offset + table_size);
}

static Section section_at(const Layout *layout, unsigned index)
{
    const uint8_t *p = layout->table + index * SECTION_HEADER_SIZE;
    Section s = {.virtual_size = pe_u32(p + 8), .rva = pe_u32(p + 12),
                 .raw_size = pe_u32(p + 16), .file_offset = pe_u32(p + 20),
                 .flags = pe_u32(p + 36)};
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

static R86PeStatus inspect_sections(Layout *layout, size_t length, R86PeImage *image)
{
    layout->mapped[layout->mapped_count++] = (R86PeRange){0, layout->headers};
    for (unsigned i = 0; i < layout->sections; ++i) {
        Section s = section_at(layout, i);
        if (!valid_section(layout, &s, length))
            return R86_PE_SECTION;
        if (s.virtual_size)
            layout->mapped[layout->mapped_count++] = (R86PeRange){s.rva, s.virtual_size};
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

/* inspect_sections has already checked every section against file and image.
 * A directory needs original bytes; zero-fill and raw padding do not count. */
static const uint8_t *directory_bytes(const uint8_t *file, const Layout *layout, R86PeRange dir)
{
    if (!dir.rva || !dir.size)
        return NULL;
    for (unsigned i = 0; i < layout->sections; ++i) {
        Section s = section_at(layout, i);
        if (dir.rva >= s.rva && fits(s.copy_size, dir.rva - s.rva, dir.size))
            return file + s.file_offset + (dir.rva - s.rva);
    }
    return NULL;
}

/* Microsoft PE Format, ".rsrc Section": root header and 8-byte entries. */
static int valid_resource(const uint8_t *root, size_t size)
{
    if (!root || size < 16)
        return 0;
    uint32_t entries = (uint32_t)pe_u16(root + 12) + pe_u16(root + 14);
    return entries <= (size - 16) / 8;
}

/* PE/COFF Certificate Table offsets are absolute file positions. These
 * records are metadata outside the mapped sections. Check their layout. */
static int valid_certificates(const uint8_t *file, size_t length, const Layout *layout,
                              R86PeRange file_range)
{
    uint32_t offset = file_range.rva;
    uint32_t remaining = file_range.size;
    if (offset < layout->headers || offset % 8 || remaining < 8 || remaining % 8 ||
        !fits(length, offset, remaining))
        return 0;

    for (unsigned i = 0; i < layout->sections; ++i) {
        Section s = section_at(layout, i);
        if (overlap(offset, remaining, s.file_offset, s.raw_size)) return 0;
    }
    const uint8_t *record = file + offset;
    while (remaining) {
        uint32_t size = pe_u32(record);
        if (size < 8 || size > remaining) return 0;
        /* remaining is eight-byte aligned, so the rounded size still fits. */
        uint32_t padded = ((size - 1) | UINT32_C(7)) + 1;
        record += padded;
        remaining -= padded;
    }
    return 1;
}

static R86PeStatus read_directories(const uint8_t *file, size_t length, Layout *layout,
                                    R86PeImportError *error)
{
    for (uint32_t i = 0; i < layout->directory_count; ++i) {
        const uint8_t *dir = layout->directory_table + 8 * i;
        R86PeRange range = {pe_u32(dir), pe_u32(dir + 4)};
        if (!range.rva && !range.size)
            continue;
        switch (i) {
        case 1:  layout->dirs.descriptors = range; break;
        case 12: layout->dirs.iat = range; break;
        case 10:
            if (!directory_bytes(file, layout, range)) return R86_PE_LOAD_CONFIG;
            layout->dirs.config = range;
            continue;
        case 2:
            if (!valid_resource(directory_bytes(file, layout, range), range.size))
                return R86_PE_RESOURCE;
            layout->dirs.resources = range;
            continue;
        case 4:
            if (!valid_certificates(file, length, layout, range)) return R86_PE_CERTIFICATE;
            continue;
        case 5: {
            const uint8_t *bytes = directory_bytes(file, layout, range);
            if (!bytes || range.rva % 4 || (layout->flags & 1)) /* RELOCS_STRIPPED */
                return R86_PE_RELOCATION;
            R86PeStatus status = r86_pe_check_relocations(bytes, range.size, layout->image_size,
                                                         layout->mapped, layout->mapped_count);
            if (status != R86_PE_OK)
                return status;
            continue;
        }
        case 9:
            if (range.rva % 4 || range.size != 24 || !directory_bytes(file, layout, range))
                return R86_PE_TLS;
            layout->dirs.tls = range;
            continue;
        case 6:
            /* IMAGE_DEBUG_DIRECTORY entries are 28 bytes. The execution
             * path leaves the metadata's optional payloads unread. */
            if (range.rva % 4 || range.size % 28 || !directory_bytes(file, layout, range))
                return R86_PE_DEBUG;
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
        if (!s.virtual_size)
            continue;
        const uint8_t *original = s.copy_size ? file + s.file_offset : NULL;
        regions[count++] = (R86PeRegion){.range = {s.rva, s.copy_size}, .original = original,
            .virtual_size = s.virtual_size, .executable = (s.flags & UINT32_C(0x20000000)) != 0,
            .writable = (s.flags & UINT32_C(0x80000000)) != 0};
        if (s.copy_size)
            memcpy(image->bytes + s.rva, original, s.copy_size);
    }
    image->resource_rva = layout->dirs.resources.rva;
    image->resource_size = layout->dirs.resources.size;
    R86PeStatus status = r86_pe_load_tls(layout->dirs.tls, regions, count, image);
    if (status != R86_PE_OK) return status;
    status = r86_pe_load_config(layout->dirs.config, regions, count, image);
    if (status != R86_PE_OK) return status;
    return r86_pe_bind_imports(&layout->dirs, regions, count, image, error);
}

static R86PeStatus load(const uint8_t *file, size_t length, R86PeImage *out,
                        R86PeImportError *error, int process)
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

    /* check_layout reserves the full stack below the guest API identifiers.
     * A high preferred base can leave less room for the optional heap. */
    uint32_t spare = R86_API_CREATE_FILE_W - layout.base - layout.image_size - STACK_BYTES;
    uint32_t heap_size = spare < MAX_HEAP_BYTES ? spare & ~UINT32_C(3) : MAX_HEAP_BYTES;
    R86PeImage image = {.size = (size_t)layout.image_size + heap_size + STACK_BYTES,
                        .image_size = layout.image_size, .heap_size = heap_size, .base = layout.base,
                        .subsystem = layout.subsystem};
    if (process) {
        /* Bounded general heap, CRT data and a separate 1 MiB guest stack. */
        image.process_rva = image.image_size + heap_size;
        image.process_size = 64u * 1024 * 1024;
        image.size = (size_t)image.process_rva + image.process_size + 1024u * 1024;
        if ((uint64_t)image.base + image.size > R86_PROCESS_IMPORT_BASE)
            return R86_PE_LAYOUT;
    }
    status = inspect_sections(&layout, length, &image);
    if (status != R86_PE_OK)
        return status;
    status = read_directories(file, length, &layout, error);
    if (status != R86_PE_OK)
        return status;
    if (layout.dirs.tls.size && !process)
        return R86_PE_TLS_PROCESS;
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

R86PeStatus r86_pe_load_process(const uint8_t *file, size_t length, R86PeImage *out,
                                R86PeImportError *error)
{
    return load(file, length, out, error, 1);
}

R86PeStatus r86_pe_load_ex(const uint8_t *file, size_t length, R86PeImage *out,
                           R86PeImportError *error)
{
    return load(file, length, out, error, 0);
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
    case R86_PE_CERTIFICATE: return "invalid PE certificate table";
    case R86_PE_DEBUG: return "invalid PE debug directory";
    case R86_PE_TLS: return "invalid or unsupported PE TLS directory";
    case R86_PE_TLS_PROCESS: return "PE TLS directory requires process mode";
    case R86_PE_RELOCATION: return "invalid PE base relocation directory";
    case R86_PE_RELOCATION_TYPE: return "unsupported i386 base relocation type";
    case R86_PE_LOAD_CONFIG: return "invalid or unsupported PE load configuration";
    case R86_PE_COOKIE_FAILURE: return "unable to initialize guest security cookie";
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
