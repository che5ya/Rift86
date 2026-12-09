#include "window_menu.h"
#include "pe_bytes.h"

#include <stdlib.h>

enum {
    INFO_STATE = 1, INFO_ID = 2, INFO_SUBMENU = 4, INFO_TYPE = 0x10, INFO_DATA = 0x20,
    INFO_STRING = 0x40, INFO_FTYPE = 0x100,
    INFO_FIELDS = INFO_STATE | INFO_ID | INFO_SUBMENU | INFO_TYPE | INFO_DATA | INFO_STRING | INFO_FTYPE
};

static int fault(R86MenuCall *c, uint32_t va)
{
    *c->value = va;
    return -1;
}

static int set_info(R86MenuCall *c, R86MenuLocation loc, const uint8_t *p, uint32_t mask)
{
    R86MenuItem item = loc.menu->items[loc.pos];
    if (mask & (INFO_TYPE | INFO_FTYPE)) {
        uint32_t type = pe_u32(p + 8);
        if (type & ~(uint32_t)MENU_TYPES) return 1;
        item.type = type;
    }
    if (mask & INFO_STATE) item.state = pe_u32(p + 12) & MENU_STATES;
    if (mask & INFO_ID) item.id = pe_u32(p + 16);
    if (mask & INFO_DATA) item.data = pe_u32(p + 32);
    if (mask & INFO_SUBMENU) {
        uint32_t id = pe_u32(p + 20);
        item.submenu = r86_menu_find(c->bridge, id);
        if (id && (!item.submenu || (item.type & MENU_SEPARATOR))) return 1;
    }
    if (item.submenu && (item.type & MENU_SEPARATOR)) return 1;
    bool update_text = (mask & INFO_STRING) || ((mask & INFO_TYPE) && !(item.type & MENU_SEPARATOR));
    if (update_text) {
        int read = r86_menu_text(c, pe_u32(p + 36), &item.text);
        if (read != 1) return read < 0 ? -1 : 1;
    }
    *c->value = r86_menu_write(loc, &item, false);
    if (!*c->value && update_text) free(item.text);
    return 1;
}

static int get_text(R86MenuCall *c, const R86MenuItem *item, uint8_t *p)
{
    uint32_t address = pe_u32(p + 36), capacity = pe_u32(p + 40), length = 0;
    const uint16_t *text = item->type & MENU_SEPARATOR ? NULL : item->text;
    while (text && text[length]) ++length;
    if (address && capacity) {
        if (length >= capacity) length = capacity - 1;
        uint8_t *output = r86_process_span(c->bridge->process, address, (size_t)(length + 1) * 2, 1);
        if (!output) return fault(c, address);
        for (uint32_t i = 0; i < length; ++i) {
            output[2*i] = (uint8_t)text[i];
            output[2*i + 1] = (uint8_t)(text[i] >> 8);
        }
        output[2*length] = output[2*length + 1] = 0;
    }
    r86_put_u32(p + 40, length);
    return 1;
}

static int get_info(R86MenuCall *c, const R86MenuItem *item, uint8_t *p, uint32_t mask)
{
    if ((mask & (INFO_TYPE | INFO_STRING)) && get_text(c, item, p) < 0) return -1;
    if (mask & (INFO_TYPE | INFO_FTYPE)) r86_put_u32(p + 8, item->type);
    if (mask & INFO_STATE) r86_put_u32(p + 12, item->state);
    if (mask & INFO_ID) r86_put_u32(p + 16, item->id);
    if (mask & INFO_SUBMENU) r86_put_u32(p + 20, item->submenu ? item->submenu->id : 0);
    if (mask & INFO_DATA) r86_put_u32(p + 32, item->data);
    *c->value = 1;
    return 1;
}

int r86_menu_item_info(R86MenuCall *c, bool set)
{
    R86MenuLocation loc = r86_menu_locate(c->menu, c->a[1], c->a[2] != 0);
    if (!loc.menu || !c->a[3]) return 1;
    R86Process *process = c->bridge->process;
    const uint8_t *header = r86_process_span(process, c->a[3], 8, 0);
    if (!header) return fault(c, c->a[3]);
    uint32_t size = pe_u32(header), mask = pe_u32(header + 4);
    if ((size != 44 && size != 48) || (mask & ~(uint32_t)INFO_FIELDS)) return 1;
    uint8_t *p = r86_process_span(process, c->a[3], size, !set);
    if (!p) return fault(c, c->a[3]);
    return set ? set_info(c, loc, p, mask) : get_info(c, &loc.menu->items[loc.pos], p, mask);
}
