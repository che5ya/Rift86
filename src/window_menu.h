#ifndef RIFT86_WINDOW_MENU_H
#define RIFT86_WINDOW_MENU_H
#include "window_internal.h"
#include <stdbool.h>

enum {
    MENU_DISABLED = 3, MENU_CHECKED = 8, MENU_POPUP = 0x10, MENU_BREAKS = 0x60,
    MENU_BY_POSITION = 0x400, MENU_SEPARATOR = 0x800,
    MENU_TYPES = MENU_BREAKS | MENU_SEPARATOR | 0x200 | 0x6000,
    MENU_STATES = MENU_DISABLED | MENU_CHECKED | 0x1000
};

typedef struct R86Menu R86Menu;
typedef struct {
    uint32_t id, type, state, data;
    uint16_t *text;
    R86Menu *submenu;
} R86MenuItem;

struct R86Menu {
    R86Menu *next, *parent;
    R86MenuItem *items;
    size_t count, capacity;
    uintptr_t native;
    uint32_t id, window;
};

typedef struct { R86Menu *menu; size_t pos; } R86MenuLocation;
typedef struct {
    R86WindowBridge *bridge;
    R86Menu *menu;
    uint32_t a[5], *value;
} R86MenuCall;

enum {
    MENU_APPEND, MENU_INSERT, MENU_MODIFY, MENU_REMOVE, MENU_DELETE,
    MENU_CHECK, MENU_ENABLE, MENU_RADIO, MENU_COUNT, MENU_ID, MENU_STATE, MENU_CHILD
};

R86Menu *r86_menu_find(const R86WindowBridge *b, uint32_t id);
bool r86_menu_can_attach(const R86Menu *parent, const R86Menu *child);
void r86_menu_drop(R86WindowBridge *b, R86Menu *root);
R86MenuLocation r86_menu_locate(R86Menu *root, uint32_t selector, bool by_position);
int r86_menu_item_dispatch(R86MenuCall *c, unsigned op);
int r86_menu_item_info(R86MenuCall *c, bool set);
int r86_menu_text(R86MenuCall *c, uint32_t va, uint16_t **out);
bool r86_menu_write(R86MenuLocation loc, R86MenuItem *item, bool insert);
#endif
