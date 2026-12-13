/* Win86emu USER32 stub arities: LoadIconW/LoadCursorW 2, SetCursor 1.
 * Guest module IDs resolve through its PE resources. OS objects live only here. */
#include "process_icons.h"
#include "pe_bytes.h"
#include "pe_resources.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum { ICON_ID = 0x74000000, MODULE_BIT = 0x10000, CURSOR_BIT = 0x20000,
       BORROWED_ID = 0x74100000, CREATED_ID = 0x74200000, BAD_HANDLE = 6, NO_MEMORY = 8, BAD_DATA = 1812 };
struct R86IconResource {
    R86IconResource *next;
    uint32_t id;
    uintptr_t native;
    int cursor, owned;
};

int r86_icons_supported(const char *name)
{
    return !strcmp(name, "LoadIconW") || !strcmp(name, "LoadCursorW") || !strcmp(name, "SetCursor") ||
           !strcmp(name, "GetCursor") || !strcmp(name, "DestroyCursor") || !strcmp(name, "DestroyIcon");
}

int r86_icons_host(const R86IconBridge *b, uint32_t id, int cursor, uintptr_t *native)
{
    *native = 0;
    if (!id) return 1;
    for (R86IconResource *r = b ? b->resources : NULL; r; r = r->next) {
        if (r->id == id && r->cursor == cursor) { *native = r->native; return 1; }
    }
    return 0;
}

static int fail(R86IconBridge *b, uint32_t error, uint32_t *value)
{
    b->platform->last_error = error;
    *value = 0;
    return 1;
}

static int stock(unsigned id, int cursor)
{
    if (!cursor) return (id >= 32512 && id <= 32518);
    return (id >= 32512 && id <= 32516) || (id >= 32640 && id <= 32646) ||
           (id >= 32648 && id <= 32651);
}

static unsigned language(void)
{
#ifdef _WIN32
    return GetThreadUILanguage();
#else
    return 0x0409;
#endif
}

/* Packed GRPICONDIR and GRPICONDIRENTRY (14 bytes, unlike a disk ICO).
 * Select display size/color using Windows; headless uses a 32x32 32-bit desktop. */
static unsigned image_width(const uint8_t *entry, int cursor)
{
    return cursor ? pe_u16(entry) : entry[0] ? entry[0] : 256;
}

static unsigned image_height(const uint8_t *entry, int cursor)
{
    return cursor ? pe_u16(entry + 2) / 2 : entry[1] ? entry[1] : 256;
}

static const uint8_t *select_entry(const uint8_t *group, unsigned count, int cursor)
{
#ifdef _WIN32
    size_t bytes = 6u + 14u * count;
    uint8_t *aligned = malloc(bytes);
    if (!aligned) return NULL;
    memcpy(aligned, group, bytes);
    int id = LookupIconIdFromDirectoryEx(aligned, !cursor,
        GetSystemMetrics(cursor ? SM_CXCURSOR : SM_CXICON),
        GetSystemMetrics(cursor ? SM_CYCURSOR : SM_CYICON), LR_DEFAULTCOLOR);
    free(aligned);
    for (unsigned i = 0; id && i < count; ++i) {
        const uint8_t *e = group + 6 + i*14;
        if (pe_u16(e + 12) == id) return e;
    }
    return NULL;
#else
    const uint8_t *best = NULL;
    unsigned distance = UINT32_MAX, depth = 0;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *e = group + 6 + i*14;
        int width = (int)image_width(e, cursor), height = (int)image_height(e, cursor);
        unsigned delta = (unsigned)(abs(width - 32) + abs(height - 32));
        if (delta < distance || (delta == distance && pe_u16(e+6) > depth)) {
            best = e; distance = delta; depth = pe_u16(e+6);
        }
    }
    return best;
#endif
}

/* Check both XOR and AND bitmap scanlines before USER32 sees a guest DIB. */
static int bitmap_valid(unsigned width, unsigned height, const uint8_t *dib, uint32_t size)
{
    if (!width || !height || size < 40 || pe_u32(dib) != 40 || pe_u32(dib+4) != width ||
        pe_u32(dib+8) != 2u * height || pe_u16(dib+12) != 1 || pe_u32(dib+16)) return 0;
    unsigned bits = pe_u16(dib+14);
    if (!(bits == 1 || bits == 4 || bits == 8 || bits == 16 || bits == 24 || bits == 32)) return 0;
    uint32_t palette = pe_u32(dib+32);
    if (bits <= 8 && !palette) palette = 1u << bits;
    if (palette > (size-40)/4 || (bits <= 8 && palette > (1u << bits))) return 0;
    uint32_t color = ((width * bits + 31)/32)*4, mask = ((width + 31)/32)*4;
    return height <= (size - 40 - 4*palette) / (color + mask);
}

static int resource_image_valid(const uint8_t *entry, const uint8_t *image, uint32_t size, int cursor)
{
    unsigned width = image_width(entry, cursor), height = image_height(entry, cursor);
    if (!cursor) return bitmap_valid(width, height, image, size);
    /* RT_CURSOR starts with two hotspot WORDs. The group height includes the mask. */
    if (size < 4 || (pe_u16(entry + 2) & 1) || pe_u16(image) >= width || pe_u16(image + 2) >= height)
        return 0;
    return bitmap_valid(width, height, image + 4, size - 4);
}

static uint32_t module_image(R86IconBridge *b, unsigned id, int cursor, uintptr_t *native)
{
    const R86PeImage *image = b->platform->image;
    R86PeResource resource;
    unsigned lang = language();
    uint32_t err = r86_pe_resource(image, cursor ? 12 : 14, (uint16_t)id, (uint16_t)lang, &resource);
    if (err) return err;
    const uint8_t *g = image->bytes + resource.data_rva;
    if (resource.size < 6 || pe_u16(g) || pe_u16(g+2) != (cursor ? 2 : 1)) return BAD_DATA;
    unsigned count = pe_u16(g+4);
    if (!count || count > (resource.size-6)/14) return BAD_DATA;
    const uint8_t *e = select_entry(g, count, cursor);
    if (!e) return BAD_DATA;
    err = r86_pe_resource(image, cursor ? 1 : 3, pe_u16(e+12), (uint16_t)lang, &resource);
    if (err) return err;
    const uint8_t *dib = image->bytes + resource.data_rva;
    if (resource.size != pe_u32(e+8) || !resource_image_valid(e, dib, resource.size, cursor)) return BAD_DATA;
#ifdef _WIN32
    /* API takes a DWORD-aligned buffer; the guest's resource may be unaligned. */
    uint8_t *aligned = malloc(resource.size);
    if (!aligned) return NO_MEMORY;
    memcpy(aligned, dib, resource.size);
    HICON icon = CreateIconFromResourceEx(aligned, resource.size, !cursor, 0x30000,
                                          0, 0, LR_DEFAULTSIZE);
    free(aligned);
    if (!icon) return BAD_DATA;
    *native = (uintptr_t)icon;
#else
    *native = 0;
#endif
    return 0;
}

static int load(R86IconBridge *b, const uint8_t *args, int cursor, uint32_t *value)
{
    uint32_t module = pe_u32(args), id = pe_u32(args+4);
    if (module && module != b->platform->image->base) return fail(b, 126, value);
    if (id > UINT16_MAX) return 0; /* Named resources. */
    uint32_t key = ICON_ID | (module ? MODULE_BIT : 0) | (cursor ? CURSOR_BIT : 0) | id;
    uintptr_t native;
    if (r86_icons_host(b, key, cursor, &native)) { *value = key; return 1; }
    if (!module && !stock(id, cursor)) return fail(b, 1814, value);
    R86IconResource *r = calloc(1, sizeof *r);
    if (!r) return fail(b, NO_MEMORY, value);
    uint32_t error = 0;
    if (module) error = module_image(b, id, cursor, &r->native);
#ifdef _WIN32
    else {
        LPCWSTR name = MAKEINTRESOURCEW(id);
        r->native = cursor ? (uintptr_t)LoadCursorW(NULL, name) : (uintptr_t)LoadIconW(NULL, name);
        if (!r->native) error = 1814;
    }
#endif
    if (error) { free(r); return fail(b, error, value); }
    r->id = key; r->cursor = cursor; r->owned = module != 0;
    r->next = b->resources; b->resources = r;
    *value = key;
    return 1;
}

int r86_icons_borrow_cursor(R86IconBridge *b, uintptr_t native, uint32_t *id)
{
    *id = 0;
    if (!native) return 1;
    if (!b) return 0;
    uintptr_t current;
    if (r86_icons_host(b, b->current, 1, &current) && current == native) {
        *id = b->current;
        return 1;
    }
    for (R86IconResource *r = b->resources; r; r = r->next)
        if (r->cursor && r->native == native) { *id = r->id; return 1; }
    if (b->borrowed_serial >= 0xfffff) return 0;
    R86IconResource *r = calloc(1, sizeof *r);
    if (!r) return 0;
    *id = r->id = BORROWED_ID + ++b->borrowed_serial;
    r->cursor = 1; r->native = native; r->next = b->resources; b->resources = r;
    return 1;
}

static int set(R86IconBridge *b, uint32_t id, uint32_t *value)
{
    uintptr_t native;
    if (!r86_icons_host(b, id, 1, &native)) return fail(b, BAD_HANDLE, value);
#ifdef _WIN32
    uintptr_t old = (uintptr_t)SetCursor((HCURSOR)native);
    if (!r86_icons_borrow_cursor(b, old, value)) {
        SetCursor((HCURSOR)old);
        return fail(b, NO_MEMORY, value);
    }
    if (!b->cursor_changed) b->initial_cursor = old;
    b->last_cursor = native; b->cursor_changed = 1;
#else
    *value = b->current;
#endif
    b->current = id;
    return 1;
}

uint32_t r86_icons_adopt(R86IconBridge *b, uintptr_t native, int cursor)
{
    if (b->created_serial >= 0xfffff) return 0;
    R86IconResource *r = malloc(sizeof *r);
    if (!r) return 0;
    *r = (R86IconResource){.next=b->resources, .id=CREATED_ID + ++b->created_serial,
                          .native=native, .cursor=cursor, .owned=1};
    b->resources = r;
    return r->id;
}

static int destroy_created(R86IconBridge *b, uint32_t id, int cursor, uint32_t *value)
{
    if (id <= CREATED_ID) return fail(b, BAD_HANDLE, value);
    R86IconResource **link = &b->resources;
    while (*link && (*link)->id != id) link = &(*link)->next;
    R86IconResource *r = *link;
    if (!r || r->cursor != cursor) return fail(b, BAD_HANDLE, value);
#ifdef _WIN32
    BOOL removed = cursor ? DestroyCursor((HCURSOR)r->native) : DestroyIcon((HICON)r->native);
    if (!removed) return fail(b, GetLastError(), value);
#endif
    if (b->current == id) b->current = 0;
    *link = r->next;
    free(r);
    *value = 1;
    return 1;
}

int r86_icons_dispatch(R86IconBridge *b, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value)
{
    if (!r86_icons_supported(name)) return 0;
    if (!strcmp(name, "GetCursor")) {
        *argc = 0;
#ifdef _WIN32
        if (!r86_icons_borrow_cursor(b, (uintptr_t)GetCursor(), value)) return fail(b, NO_MEMORY, value);
#else
        *value = b->current;
#endif
        return 1;
    }
    int setting = !strcmp(name, "SetCursor");
    int destroy_cursor = !strcmp(name, "DestroyCursor"), destroy_icon = !strcmp(name, "DestroyIcon");
    unsigned words = setting || destroy_cursor || destroy_icon ? 1u : 2u;
    const uint8_t *args = r86_process_span(b->platform->process, args_va, 4*words, 0);
    if (*argc < words || !args) { *value = args_va; return -1; }
    *argc = words;
    if (setting) return set(b, pe_u32(args), value);
    if (words == 1) return destroy_created(b, pe_u32(args), destroy_cursor, value);
    return load(b, args, !strcmp(name, "LoadCursorW"), value);
}

void r86_icons_close(R86IconBridge *b)
{
#ifdef _WIN32
    if (b->cursor_changed && (uintptr_t)GetCursor() == b->last_cursor)
        SetCursor((HCURSOR)b->initial_cursor);
#endif
    while (b->resources) {
        R86IconResource *r = b->resources;
        b->resources = r->next;
#ifdef _WIN32
        if (r->owned) {
            if (r->cursor) DestroyCursor((HCURSOR)r->native);
            else DestroyIcon((HICON)r->native);
        }
#endif
        free(r);
    }
    b->current = 0; b->cursor_changed = 0;
}
