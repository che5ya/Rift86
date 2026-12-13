#include "window_menu.h"
#include "pe_bytes.h"
#include "pe_resources.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum {
    NEW_MENU = MENU_CHILD + 1, NEW_POPUP, DESTROY, ATTACH, GET_ATTACHED, DRAW_BAR, GET_INFO, SET_INFO, LOAD
};
static const struct { const char *name; unsigned words, op; } apis[] = {
    {"CreateMenu", 0, NEW_MENU}, {"CreatePopupMenu", 0, NEW_POPUP}, {"DestroyMenu", 1, DESTROY},
    {"AppendMenuW", 4, MENU_APPEND}, {"InsertMenuW", 5, MENU_INSERT}, {"ModifyMenuW", 5, MENU_MODIFY},
    {"RemoveMenu", 3, MENU_REMOVE}, {"DeleteMenu", 3, MENU_DELETE},
    {"CheckMenuItem", 3, MENU_CHECK}, {"EnableMenuItem", 3, MENU_ENABLE}, {"CheckMenuRadioItem", 5, MENU_RADIO},
    {"GetMenuItemCount", 1, MENU_COUNT}, {"GetMenuItemID", 2, MENU_ID},
    {"GetMenuState", 3, MENU_STATE}, {"GetSubMenu", 2, MENU_CHILD},
    {"SetMenu", 2, ATTACH}, {"GetMenu", 1, GET_ATTACHED}, {"DrawMenuBar", 1, DRAW_BAR},
    {"GetMenuItemInfoW", 4, GET_INFO}, {"SetMenuItemInfoW", 4, SET_INFO}, {"LoadMenuW", 2, LOAD}
};

R86Menu *r86_menu_find(const R86WindowBridge *b, uint32_t id)
{
    for (R86Menu *m = b->menus; m; m = m->next)
        if (m->id == id) return m;
    return NULL;
}

uint32_t r86_window_popup_id(void *window, uintptr_t native)
{
    const R86Window *w = window;
    if (!native || !w->menu) return 0;
    for (const R86Menu *m = w->bridge->menus; m; m = m->next) {
        if (m->native != native || !m->parent) continue;
        const R86Menu *root = m->parent;
        while (root->parent) root = root->parent;
        if (root->id == w->menu && root->window == w->hwnd) return m->id;
    }
    return 0;
}

bool r86_menu_can_attach(const R86Menu *parent, const R86Menu *child)
{
    if (!child || child->parent || child->window) return false;
    for (const R86Menu *m = parent; m; m = m->parent)
        if (m == child) return false;
    return true;
}

static uint32_t new_menu(R86WindowBridge *b, bool popup)
{
    if (!b->next_menu) b->next_menu = 0x75000000;
    if (b->next_menu == 0x76000000) return 0;
    R86Menu *m = calloc(1, sizeof *m);
    if (!m) return 0;
#ifdef _WIN32
    m->native = (uintptr_t)(popup ? CreatePopupMenu() : CreateMenu());
    if (!m->native) { free(m); return 0; }
#else
    (void)popup;
#endif
    m->id = b->next_menu++;
    m->next = b->menus;
    b->menus = m;
    return m->id;
}

/* The host destroys submenu handles when their root is destroyed. Retire the
 * guest tree iteratively and remove every mapping as its last item goes away. */
void r86_menu_drop(R86WindowBridge *b, R86Menu *root)
{
    R86Menu *m = root;
    while (m) {
        if (m->count) {
            R86MenuItem *item = &m->items[--m->count];
            free(item->text);
            if (item->submenu) m = item->submenu;
        } else {
            R86Menu **slot = &b->menus;
            while (*slot != m) slot = &(*slot)->next;
            *slot = m->next;
            R86Menu *parent = m == root ? NULL : m->parent;
            free(m->items);
            free(m);
            m = parent;
        }
    }
}

void r86_window_menu_destroyed(R86WindowBridge *b, uint32_t id)
{
    r86_menu_drop(b, r86_menu_find(b, id));
}

void r86_window_menu_close(R86WindowBridge *b)
{
    while (b->menus) {
        R86Menu *root = b->menus;
        while (root->parent) root = root->parent;
#ifdef _WIN32
        /* The HWND cleanup precedes this. A window destroys its attached menu. */
        if (!root->window) DestroyMenu((HMENU)root->native);
#endif
        r86_menu_drop(b, root);
    }
}

static uint32_t destroy_menu(R86MenuCall *c)
{
    R86Menu *m = c->menu;
    if (!m || m->parent || m->window) return 0;
#ifdef _WIN32
    if (!DestroyMenu((HMENU)m->native)) return 0;
#endif
    r86_menu_drop(c->bridge, m);
    return 1;
}

typedef struct { const uint8_t *next, *end; } MenuTemplate;
enum { TEMPLATE_END = 0x80, MENU_DEPTH_LIMIT = 16 };

static uint16_t *template_text(MenuTemplate *source)
{
    const uint8_t *p = source->next;
    while (source->end - p >= 2) {
        if (!pe_u16(p)) {
            size_t count = (size_t)(p - source->next) / 2 + 1;
            uint16_t *text = malloc(count * sizeof *text);
            if (!text) return NULL;
            for (size_t i = 0; i < count; ++i) text[i] = pe_u16(source->next + 2*i);
            source->next = p + 2;
            return text;
        }
        p += 2;
    }
    return NULL;
}

static bool template_items(R86WindowBridge *b, R86Menu *menu, MenuTemplate *source, unsigned depth)
{
    if (depth == MENU_DEPTH_LIMIT) return false;
    uint32_t flags;
    do {
        if (source->end - source->next < 2) return false;
        flags = pe_u16(source->next);
        source->next += 2;
        if (flags & ~(uint32_t)(MENU_TYPES | MENU_STATES | MENU_POPUP | TEMPLATE_END)) return false;
        bool popup = (flags & MENU_POPUP) != 0;
        R86MenuItem item = {.type = flags & MENU_TYPES, .state = flags & MENU_STATES};
        if (!popup) {
            if (source->end - source->next < 2) return false;
            item.id = pe_u16(source->next);
            source->next += 2;
        }
        item.text = template_text(source);
        if (!item.text) return false;
        if (!popup && !item.id && !item.text[0]) item.type |= MENU_SEPARATOR;
        if (popup) item.submenu = r86_menu_find(b, new_menu(b, true));
        if ((popup && !item.submenu) || !r86_menu_write((R86MenuLocation){menu, menu->count}, &item, true)) {
            if (item.submenu) destroy_menu(&(R86MenuCall){.bridge=b, .menu=item.submenu});
            free(item.text);
            return false;
        }
        if (popup && !template_items(b, item.submenu, source, depth + 1)) return false;
    } while (!(flags & TEMPLATE_END));
    return true;
}

static uint32_t load_menu(R86WindowBridge *b, uint32_t id)
{
    if (!id || id > UINT16_MAX) return 0;
    uint16_t language = 0x0409;
#ifdef _WIN32
    language = GetThreadUILanguage();
#endif
    R86PeResource resource;
    if (r86_pe_resource(b->image, 4, (uint16_t)id, language, &resource) || resource.size < 4) return 0;
    const uint8_t *raw = b->image->bytes + resource.data_rva;
    size_t offset = 4u + pe_u16(raw + 2);
    if (pe_u16(raw) || offset > resource.size) return 0; /* Standard MENU template. */
    R86Menu *menu = r86_menu_find(b, new_menu(b, false));
    if (!menu) return 0;
    MenuTemplate source = {.next = raw + offset, .end = raw + resource.size};
    if (template_items(b, menu, &source, 0)) return menu->id;
    destroy_menu(&(R86MenuCall){.bridge=b, .menu=menu});
    return 0;
}

static uint32_t attach(R86Window *w, uint32_t id)
{
    R86Menu *m = r86_menu_find(w->bridge, id);
    if ((w->style & 0x40000000) || (id && w->menu != id && !r86_menu_can_attach(NULL, m)))
        return 0;
#ifdef _WIN32
    if (!SetMenu(w->host.window, m ? (HMENU)m->native : NULL)) return 0;
#endif
    R86Menu *old = r86_menu_find(w->bridge, w->menu);
    if (old) old->window = 0;
    w->menu = id;
    if (m) m->window = w->hwnd;
    return 1;
}

void r86_window_class_menu(R86Window *window)
{
    if (!window->wc || (window->style & 0x40000000) || !window->bridge->process) return;
    uint32_t id = load_menu(window->bridge, window->wc->menu_id);
    if (id && !attach(window, id))
        destroy_menu(&(R86MenuCall){.bridge=window->bridge, .menu=r86_menu_find(window->bridge, id)});
}

static uint32_t window_menu(R86MenuCall *c, unsigned op)
{
    R86Window *w = r86_window_lookup(c->bridge, c->a[0]);
    if (!w) return 0;
    if (op == ATTACH) return attach(w, c->a[1]);
    if (op == GET_ATTACHED) return w->menu;
#ifdef _WIN32
    return DrawMenuBar(w->host.window) != 0;
#else
    return 1;
#endif
}

int r86_window_menu_dispatch(R86WindowBridge *b, const char *name, uint32_t va,
                             uint32_t *argc, uint32_t *value)
{
    if (!b->process) return 0;
    for (unsigned i = 0; i < sizeof apis / sizeof apis[0]; ++i) {
        if (strcmp(apis[i].name, name)) continue;
        unsigned words = apis[i].words, op = apis[i].op;
        const uint8_t *frame = words ? r86_process_span(b->process, va, 4 * words, 0) : NULL;
        if (*argc < words || (words && !frame)) { *value = va; return -1; }
        *argc = words;
        *value = 0;
        R86MenuCall c = {.bridge = b, .value = value};
        for (unsigned j = 0; j < words; ++j) c.a[j] = pe_u32(frame + 4*j);
        c.menu = r86_menu_find(b, c.a[0]);
        if (op <= MENU_CHILD) return r86_menu_item_dispatch(&c, op);
        if (op == GET_INFO || op == SET_INFO) return r86_menu_item_info(&c, op == SET_INFO);
        if (op == NEW_MENU || op == NEW_POPUP) *value = new_menu(b, op == NEW_POPUP);
        else if (op == LOAD) *value = c.a[0] == b->image->base ? load_menu(b, c.a[1]) : 0;
        else if (op == DESTROY) *value = destroy_menu(&c);
        else *value = window_menu(&c, op);
        return 1;
    }
    return 0;
}
