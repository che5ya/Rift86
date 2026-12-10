/* Page-file-backed sections live in the guest arena. Section handles, views
 * and consumers each own a reference to the same backing bytes. */
#include "process_mapping.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>

#define MAPPING_BASE UINT32_C(0x7e000000)
#define MAPPING_SERIAL_MASK UINT32_C(0x00ffffff)

struct R86Section {
    R86Section *next;
    uint32_t id, base, bytes, references;
};

typedef struct R86MappingView {
    struct R86MappingView *next;
    R86Section *section;
    uint32_t base;
} R86MappingView;

static R86Section *find_section(R86MappingBridge *b, uint32_t id)
{
    if (!b || !id) return NULL;
    for (R86Section *s = b->sections; s; s = s->next)
        if (s->id == id) return s;
    return NULL;
}

R86Section *r86_mapping_pin(R86MappingBridge *b, uint32_t id, uint32_t offset,
                            uint32_t bytes, uint32_t *address)
{
    R86Section *s = find_section(b, id);
    if (!s || offset >= s->bytes || bytes > s->bytes - offset || s->references == UINT32_MAX)
        return NULL;
    ++s->references;
    *address = s->base + offset;
    return s;
}

void r86_mapping_unpin(R86MappingBridge *b, R86Section *section)
{
    if (--section->references) return;
    R86Section **link = &b->sections;
    while (*link != section) link = &(*link)->next;
    *link = section->next;
    r86_process_free_mapping(b->platform->process, section->base);
    free(section);
}

static uint32_t fail(R86MappingBridge *b, uint32_t error)
{
    b->platform->last_error = error;
    return 0;
}

static uint32_t create_mapping(R86MappingBridge *b, const uint32_t *a)
{
    if (a[0] != UINT32_MAX || a[1] || a[2] != 4 || a[5]) return fail(b, 87);
    if (a[3] || !a[4]) return fail(b, 87);
    if (b->serial == MAPPING_SERIAL_MASK) return fail(b, 4);
    R86Section *s = malloc(sizeof *s);
    if (!s) return fail(b, 8);
    uint32_t base = r86_process_alloc_mapping(b->platform->process, a[4]);
    if (!base) { free(s); return fail(b, 8); }
    *s = (R86Section){.next = b->sections, .id = MAPPING_BASE + ++b->serial,
                      .base = base, .bytes = a[4], .references = 1};
    b->sections = s;
    return s->id;
}

static uint32_t map_view(R86MappingBridge *b, const uint32_t *a)
{
    if (!find_section(b, a[0])) return fail(b, 6);
    if (a[1] != 2 && a[1] != 0xf001f) return fail(b, 5); /* FILE_MAP_WRITE and FILE_MAP_ALL_ACCESS */
    if (a[3] & 0xffff) return fail(b, 1132); /* ERROR_MAPPED_ALIGNMENT */
    if (a[2]) return fail(b, 487);
    R86MappingView *view = malloc(sizeof *view);
    if (!view) return fail(b, 8);
    uint32_t base = 0;
    R86Section *s = r86_mapping_pin(b, a[0], a[3], a[4], &base);
    if (!s) { free(view); return fail(b, 487); }
    *view = (R86MappingView){.next = b->views, .section = s, .base = base};
    b->views = view;
    return base;
}

static uint32_t unmap_view(R86MappingBridge *b, uint32_t address)
{
    R86MappingView **link = &b->views;
    while (*link && (*link)->base != address) link = &(*link)->next;
    if (!*link) return fail(b, 487);
    R86MappingView *view = *link;
    *link = view->next;
    r86_mapping_unpin(b, view->section);
    free(view);
    return 1;
}

static uint32_t close_handle(R86MappingBridge *b, uint32_t id)
{
    R86Section *s = find_section(b, id);
    if (!s) return fail(b, 6);
    s->id = 0;
    r86_mapping_unpin(b, s);
    return 1;
}

enum { CREATE, MAP, UNMAP, CLOSE, MAPPING_OPS };
static const struct { const char *name; unsigned words; } exports[MAPPING_OPS] = {
    [CREATE] = {"CreateFileMappingW", 6}, [MAP] = {"MapViewOfFile", 5},
    [UNMAP] = {"UnmapViewOfFile", 1}, [CLOSE] = {"CloseHandle", 1}
};

static unsigned mapping_op(const char *name)
{
    for (unsigned i = 0; i < MAPPING_OPS; ++i)
        if (!strcmp(name, exports[i].name)) return i;
    return MAPPING_OPS;
}

int r86_mapping_supported(const char *name)
{
    return mapping_op(name) < CLOSE;
}

int r86_mapping_dispatch(R86MappingBridge *b, const char *name, uint32_t va,
                         uint32_t *argc, uint32_t *value)
{
    unsigned op = mapping_op(name);
    if (op == MAPPING_OPS) return 0;
    unsigned words = exports[op].words;
    const uint8_t *frame = r86_process_span(b->platform->process, va, words * 4, 0);
    if (!frame || *argc < words) { *value = va; return -1; }
    uint32_t a[6];
    for (unsigned i = 0; i < words; ++i) a[i] = pe_u32(frame + 4*i);
    if (op == CLOSE && (a[0] & ~MAPPING_SERIAL_MASK) != MAPPING_BASE) return 0;
    *argc = words;
    switch (op) {
    case CREATE: *value = create_mapping(b, a); break;
    case MAP: *value = map_view(b, a); break;
    case UNMAP: *value = unmap_view(b, a[0]); break;
    default: *value = close_handle(b, a[0]); break;
    }
    return 1;
}

void r86_mapping_close(R86MappingBridge *b)
{
    while (b->views) unmap_view(b, b->views->base);
    while (b->sections) r86_mapping_unpin(b, b->sections);
}
