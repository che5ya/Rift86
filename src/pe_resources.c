/* Microsoft PE/COFF, ".rsrc Section". All tree offsets are relative to
 * the resource root; the data-entry payload offset is an image RVA. */
#include "pe_resources.h"
#include "pe_bytes.h"

#define SUBDIRECTORY UINT32_C(0x80000000)
enum { INVALID_DATA = 1812, NO_TYPE = 1813, NO_NAME = 1814, NO_LANGUAGE = 1815 };

typedef struct {
    const uint8_t *root;
    uint32_t size;
} Resources;

typedef struct {
    const uint8_t *entries;
    unsigned count;
} IdTable;

static const uint8_t *at(Resources tree, uint32_t off, uint32_t size)
{
    return off <= tree.size && size <= tree.size - off ? tree.root + off : NULL;
}

static int ids(Resources tree, uint32_t off, IdTable *table)
{
    const uint8_t *header = at(tree, off, 16);
    if (!header) return 0;
    unsigned named = pe_u16(header + 12), numeric = pe_u16(header + 14);
    if (!at(tree, off + 16, 8u * (named + numeric))) return 0;
    table->entries = header + 16 + 8 * named;
    table->count = numeric;
    return 1;
}

static uint32_t lookup(IdTable table, uint16_t id, uint32_t *target, uint32_t missing)
{
    for (unsigned n = 0; n < table.count; ++n) {
        const uint8_t *entry = table.entries + n * 8;
        if (pe_u32(entry) == id) {
            *target = pe_u32(entry + 4);
            return 0;
        }
    }
    return missing;
}

static uint32_t subtree(Resources tree, uint32_t *off, uint16_t id, uint32_t missing)
{
    IdTable table;
    uint32_t target;
    if (!ids(tree, *off, &table)) return INVALID_DATA;
    if (lookup(table, id, &target, missing)) return missing;
    if (!(target & SUBDIRECTORY)) return INVALID_DATA;
    *off = target & ~SUBDIRECTORY;
    return 0;
}

static uint32_t language_entry(Resources tree, uint32_t off, uint16_t lang, uint32_t *target)
{
    IdTable table;
    if (!ids(tree, off, &table)) return INVALID_DATA;
    if (!table.count) return NO_LANGUAGE;
    const uint16_t order[] = {0, lang, (uint16_t)(lang & 0x03ff), 0x0409};
    for (unsigned i = 0; i < sizeof order / sizeof order[0]; ++i)
        if (!lookup(table, order[i], target, NO_LANGUAGE)) return 0;
    if (pe_u32(table.entries) > UINT16_MAX) return INVALID_DATA;
    *target = pe_u32(table.entries + 4);
    return 0;
}

uint32_t r86_pe_resource(const R86PeImage *image, uint16_t type, uint16_t name,
                         uint16_t language, R86PeResource *out)
{
    if (!image->resource_size) return NO_TYPE;
    if (image->resource_rva > image->image_size || image->resource_size > image->image_size - image->resource_rva)
        return INVALID_DATA;
    Resources tree = {image->bytes + image->resource_rva, image->resource_size};
    uint32_t off = 0, entry;
    uint32_t err = subtree(tree, &off, type, NO_TYPE);
    if (!err) err = subtree(tree, &off, name, NO_NAME);
    if (!err) err = language_entry(tree, off, language, &entry);
    if (err) return err;
    const uint8_t *record = at(tree, entry, 16);
    if (!record) return INVALID_DATA;
    uint32_t data = pe_u32(record), size = pe_u32(record + 4);
    if (data < image->resource_rva || !at(tree, data - image->resource_rva, size))
        return INVALID_DATA;
    *out = (R86PeResource){image->resource_rva + entry, data, size};
    return 0;
}

int r86_pe_resource_string(const R86PeImage *image, const R86PeResource *block,
                           unsigned index, uint32_t *text_rva, uint32_t *units)
{
    if (index >= 16 || block->data_rva > image->image_size ||
        block->size > image->image_size - block->data_rva) return 0;
    uint32_t at = block->data_rva, left = block->size;
    uint32_t text = 0, length = 0;
    for (unsigned i = 0; i < 16; ++i) {
        if (left < 2) return 0;
        uint32_t count = pe_u16(image->bytes + at);
        uint32_t bytes = 2 + 2 * count;
        if (bytes > left) return 0;
        if (i == index) {
            text = at + 2;
            length = count;
        }
        at += bytes;
        left -= bytes;
    }
    *text_rva = text;
    *units = length;
    return 1;
}
