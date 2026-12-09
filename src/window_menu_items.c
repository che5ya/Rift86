#include "window_menu.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

R86MenuLocation r86_menu_locate(R86Menu *root, uint32_t selector, bool by_position)
{
    if (!root) return (R86MenuLocation){0};
    if (by_position)
        return selector < root->count ? (R86MenuLocation){root, selector} : (R86MenuLocation){0};

    /* Search nested menus as Win32 does for a command ID. The parent links
     * let even a deep tree be traversed without consuming the host stack. */
    R86Menu *m = root;
    size_t pos = 0;
    for (;;) {
        if (pos == m->count) {
            if (m == root) return (R86MenuLocation){0};
            R86Menu *child = m;
            m = m->parent;
            for (pos = 0; m->items[pos].submenu != child; ++pos) {}
            ++pos;
        } else {
            R86MenuItem *item = &m->items[pos];
            if (item->submenu) { m = item->submenu; pos = 0; }
            else if (!(item->type & MENU_SEPARATOR) && item->id == selector) return (R86MenuLocation){m, pos};
            else ++pos;
        }
    }
}

int r86_menu_text(R86MenuCall *c, uint32_t va, uint16_t **out)
{
    uint16_t text[1024] = {0};
    int result = va ? r86_window_text(c->bridge, va, text, sizeof text / sizeof *text, c->value) : 1;
    if (result != 1) return result;
    size_t n = 0;
    while (text[n]) ++n;
    *out = malloc((n + 1) * sizeof *text);
    if (!*out) return 0;
    memcpy(*out, text, (n + 1) * sizeof *text);
    return 1;
}

static bool reserve_item(R86Menu *m)
{
    if (m->count < m->capacity) return true;
    if (m->capacity >= INT32_MAX / 2 || m->capacity > SIZE_MAX / sizeof *m->items / 2) return false;
    size_t capacity = m->capacity ? m->capacity * 2 : 8;
    R86MenuItem *items = realloc(m->items, capacity * sizeof *items);
    if (!items) return false;
    m->items = items;
    m->capacity = capacity;
    return true;
}

static bool native_write(R86MenuLocation loc, R86MenuItem *item, bool insert)
{
#ifdef _WIN32
    MENUITEMINFOW info = {.cbSize = sizeof info,
        .fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_DATA | MIIM_SUBMENU,
        .fType = item->type, .fState = item->state, .wID = item->id, .dwItemData = item->data,
        .hSubMenu = item->submenu ? (HMENU)item->submenu->native : NULL};
    if (!(item->type & MENU_SEPARATOR)) {
        info.fMask |= MIIM_STRING;
        info.dwTypeData = (WCHAR *)item->text;
    }
    HMENU native = (HMENU)loc.menu->native;
    return (insert ? InsertMenuItemW(native, (UINT)loc.pos, TRUE, &info)
                   : SetMenuItemInfoW(native, (UINT)loc.pos, TRUE, &info)) != 0;
#else
    (void)loc; (void)item; (void)insert;
    return true;
#endif
}

bool r86_menu_write(R86MenuLocation loc, R86MenuItem *item, bool insert)
{
    R86Menu *m = loc.menu;
    R86MenuItem before = {0};
    if (insert) {
        if (!reserve_item(m)) return false;
    } else before = m->items[loc.pos];
    if (item->submenu != before.submenu && item->submenu && !r86_menu_can_attach(m, item->submenu))
        return false;
    if (!native_write(loc, item, insert)) return false;
    if (insert) {
        memmove(m->items + loc.pos + 1, m->items + loc.pos, (m->count - loc.pos) * sizeof *item);
        ++m->count;
    } else {
        if (before.submenu && before.submenu != item->submenu) before.submenu->parent = NULL;
        if (before.text != item->text) free(before.text);
    }
    m->items[loc.pos] = *item;
    if (item->submenu) item->submenu->parent = m;
    return true;
}

static int legacy_write(R86MenuCall *c, unsigned op)
{
    bool append = op == MENU_APPEND;
    uint32_t flags = c->a[append ? 1 : 2];
    uint32_t input_id = c->a[append ? 2 : 3];
    uint32_t input_text = c->a[append ? 3 : 4];
    if (flags & ~(uint32_t)(MENU_TYPES | MENU_STATES | MENU_POPUP | MENU_BY_POSITION)) return 1;
    R86MenuLocation loc = {c->menu, c->menu->count};
    if (!append && c->a[1] != UINT32_MAX)
        loc = r86_menu_locate(c->menu, c->a[1], (flags & MENU_BY_POSITION) != 0);
    if (!loc.menu && op == MENU_INSERT && (flags & MENU_BY_POSITION) && c->a[1] == c->menu->count)
        loc = (R86MenuLocation){c->menu, c->menu->count};
    if (!loc.menu || (op == MENU_MODIFY && loc.pos == loc.menu->count)) return 1;
    R86MenuItem item = {.id = input_id, .type = flags & MENU_TYPES, .state = flags & MENU_STATES};
    if (flags & MENU_POPUP) {
        item.submenu = r86_menu_find(c->bridge, input_id);
        if (!item.submenu || (item.type & MENU_SEPARATOR)) return 1;
        item.id = 0;
    }
    if (!(item.type & MENU_SEPARATOR)) {
        int loaded = r86_menu_text(c, input_text, &item.text);
        if (loaded != 1) return loaded < 0 ? -1 : 1;
    }
    R86Menu *previous = op == MENU_MODIFY ? loc.menu->items[loc.pos].submenu : NULL;
    *c->value = r86_menu_write(loc, &item, op != MENU_MODIFY);
    if (!*c->value) free(item.text);
    else if (previous && previous != item.submenu) {
#ifdef _WIN32
        DestroyMenu((HMENU)previous->native);
#endif
        r86_menu_drop(c->bridge, previous);
    }
    return 1;
}

static uint32_t remove_item(R86MenuCall *c, R86MenuLocation loc, bool destroy)
{
    R86Menu *m = loc.menu;
#ifdef _WIN32
    HMENU native = (HMENU)m->native;
    if (!(destroy ? DeleteMenu(native, (UINT)loc.pos, MF_BYPOSITION)
                  : RemoveMenu(native, (UINT)loc.pos, MF_BYPOSITION))) return 0;
#endif
    R86MenuItem item = m->items[loc.pos];
    --m->count;
    memmove(m->items + loc.pos, m->items + loc.pos + 1, (m->count - loc.pos) * sizeof item);
    free(item.text);
    if (item.submenu) {
        if (destroy) r86_menu_drop(c->bridge, item.submenu);
        else item.submenu->parent = NULL;
    }
    return 1;
}

static uint32_t check_radio(R86MenuCall *c)
{
    bool by_pos = (c->a[4] & MENU_BY_POSITION) != 0;
    R86MenuLocation selected = r86_menu_locate(c->menu, c->a[3], by_pos);
    if (!selected.menu || c->a[3] < c->a[1] || c->a[3] > c->a[2]) return 0;
    R86Menu *m = selected.menu;
#ifdef _WIN32
    if (!CheckMenuRadioItem((HMENU)m->native, c->a[1], c->a[2], c->a[3], c->a[4])) return 0;
#endif
    for (size_t i = 0; i < m->count; ++i) {
        R86MenuItem *item = &m->items[i];
        uint32_t key = by_pos ? (uint32_t)i : item->id;
        if (key < c->a[1] || key > c->a[2] || (item->type & MENU_SEPARATOR) || item->submenu) continue;
        if (i == selected.pos) { item->state |= MENU_CHECKED; item->type |= 0x200; }
        else item->state &= ~MENU_CHECKED;
    }
    return 1;
}

static uint32_t change_state(R86MenuLocation loc, uint32_t flags, uint32_t mask)
{
    R86MenuItem item = loc.menu->items[loc.pos];
    uint32_t previous = item.state & mask;
    item.state = (item.state & ~mask) | (flags & mask);
    return r86_menu_write(loc, &item, false) ? previous : UINT32_MAX;
}

static uint32_t query_item(R86MenuLocation loc, unsigned op)
{
    const R86MenuItem *item = &loc.menu->items[loc.pos];
    if (op == MENU_CHILD) return item->submenu ? item->submenu->id : 0;
    if (op == MENU_ID) return item->submenu ? UINT32_MAX : item->id;
#ifdef _WIN32
    return GetMenuState((HMENU)loc.menu->native, (UINT)loc.pos, MF_BYPOSITION);
#else
    return item->submenu ? ((uint32_t)item->submenu->count << 8) | MENU_POPUP | (item->state & 0xff)
                         : item->type | item->state;
#endif
}

int r86_menu_item_dispatch(R86MenuCall *c, unsigned op)
{
    uint32_t *out = c->value;
    if (op == MENU_COUNT || op == MENU_ID || op == MENU_STATE || op == MENU_CHECK || op == MENU_ENABLE)
        *out = UINT32_MAX;
    if (!c->menu) return 1;
    if (op <= MENU_MODIFY) return legacy_write(c, op);
    if (op == MENU_RADIO) { *out = check_radio(c); return 1; }
    if (op == MENU_COUNT) { *out = (uint32_t)c->menu->count; return 1; }
    bool position = op == MENU_CHILD || op == MENU_ID || (c->a[2] & MENU_BY_POSITION);
    R86MenuLocation loc = r86_menu_locate(c->menu, c->a[1], position);
    if (!loc.menu) return 1;
    if (op == MENU_REMOVE || op == MENU_DELETE) *out = remove_item(c, loc, op == MENU_DELETE);
    else if (op == MENU_ENABLE || op == MENU_CHECK)
        *out = change_state(loc, c->a[2], op == MENU_ENABLE ? MENU_DISABLED : MENU_CHECKED);
    else *out = query_item(loc, op);
    return 1;
}
