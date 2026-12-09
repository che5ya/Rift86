/* Translate the PE32 tab item record and keep its text in host-owned storage. */
#include "window_internal.h"
#include "pe_bytes.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
_Static_assert(sizeof(TCITEMW) == (sizeof(void *) == 8 ? 40 : 28), "native tab item layout");
#endif

enum { GET_COUNT = 0x1304, DELETE_ITEM = 0x1308, DELETE_ALL = 0x1309,
       GET_SELECTION = 0x130b, SET_SELECTION = 0x130c, SET_SIZE = 0x1329,
       GET_ITEM = 0x133c, SET_ITEM = 0x133d, INSERT_ITEM = 0x133e,
       TEXT = 1, IMAGE = 2, RTL = 4, PARAM = 8, STATE = 16, ITEM_BYTES = 28, MAX_TEXT = 1024 };

typedef struct {
    uint32_t mask, state, state_mask, image, data, units;
    uint16_t *label;
} TabItem;

#ifndef _WIN32
struct R86TabState {
    TabItem items[64];
    unsigned count, size;
    int selected;
};
#endif

void r86_window_tab_close(R86Window *w)
{
#ifndef _WIN32
    if (!w->tab) return;
    for (unsigned i = 0; i < w->tab->count; ++i) free(w->tab->items[i].label);
    free(w->tab);
    w->tab = NULL;
#else
    (void)w;
#endif
}

static int fault(uint32_t *value, uint32_t va)
{
    *value = va;
    return -1;
}

static void store_text(uint8_t *dest, const uint16_t *label, uint32_t units)
{
    uint32_t i = 0;
    while (label && i + 1 < units && label[i]) {
        dest[2*i] = (uint8_t)label[i];
        dest[2*i + 1] = (uint8_t)(label[i] >> 8);
        ++i;
    }
    dest[2*i] = dest[2*i + 1] = 0;
}

#ifndef _WIN32
static void update_item(TabItem *item, TabItem *data)
{
    if (data->mask & IMAGE) item->image = data->image;
    if (data->mask & PARAM) item->data = data->data;
    if (data->mask & STATE)
        item->state = (item->state & ~data->state_mask) | (data->state & data->state_mask);
    if (data->mask & TEXT) {
        free(item->label);
        item->label = data->label;
        data->label = NULL;
    }
}

static uint32_t headless_item(struct R86TabState *tab, TabItem *data, uint32_t msg, uint32_t index)
{
    if (msg == INSERT_ITEM) {
        if ((int32_t)index < 0 || tab->count == sizeof tab->items / sizeof tab->items[0]) return UINT32_MAX;
        if (index > tab->count) index = tab->count;
        memmove(tab->items + index + 1, tab->items + index, (tab->count++ - index) * sizeof tab->items[0]);
        tab->items[index] = (TabItem){0};
        update_item(tab->items + index, data);
        if (tab->selected < 0) tab->selected = 0;
        else if ((uint32_t)tab->selected >= index) ++tab->selected;
        return index;
    }
    if (index >= tab->count) return 0;
    TabItem *item = tab->items + index;
    if (msg == SET_ITEM) update_item(item, data);
    else {
        data->state = item->state & data->state_mask;
        data->image = item->image;
        data->data = item->data;
        if (data->units) {
            uint32_t i = 0;
            while (item->label && i + 1 < data->units && item->label[i]) {
                data->label[i] = item->label[i];
                ++i;
            }
            data->label[i] = 0;
        }
    }
    return 1;
}
#endif

static uint32_t use_item(R86Window *w, TabItem *item, uint32_t msg, uint32_t index)
{
#ifdef _WIN32
    TCITEMW native = {.mask = item->mask, .dwState = item->state, .dwStateMask = item->state_mask,
        .pszText = (WCHAR *)item->label, .cchTextMax = (int)item->units,
        .iImage = (int)item->image, .lParam = (LPARAM)(intptr_t)(int32_t)item->data};
    LRESULT result = SendMessageW(w->host.window, msg, index, (LPARAM)&native);
    if (msg == GET_ITEM && result) {
        item->state = native.dwState;
        item->image = (uint32_t)native.iImage;
        item->data = (uint32_t)native.lParam;
        item->label = (uint16_t *)native.pszText;
    }
    return (uint32_t)result;
#else
    return headless_item(w->tab, item, msg, index);
#endif
}

static int tab_item(R86Window *w, const uint32_t *a, uint32_t *value)
{
    bool get = a[1] == GET_ITEM;
    *value = a[1] == INSERT_ITEM ? UINT32_MAX : 0;
    if (!a[3]) return 1;
    uint8_t *raw = r86_process_span(w->bridge->process, a[3], ITEM_BYTES, get);
    if (!raw) return fault(value, a[3]);
    uint32_t mask = pe_u32(raw), text_va = pe_u32(raw + 12);
    if (mask & ~(uint32_t)(TEXT | IMAGE | RTL | PARAM | STATE)) return 1;
    TabItem item = {.mask = mask, .state = pe_u32(raw + 4), .state_mask = pe_u32(raw + 8),
        .image = pe_u32(raw + 20), .data = pe_u32(raw + 24)};
    uint16_t text[MAX_TEXT] = {0};
    uint8_t *dest = NULL;
    if (mask & TEXT) {
        if (get && text_va && (int32_t)pe_u32(raw + 16) > 0) {
            uint32_t capacity = pe_u32(raw + 16);
            item.units = capacity < MAX_TEXT ? capacity : MAX_TEXT;
            dest = r86_process_span(w->bridge->process, text_va, item.units * 2, 1);
            if (!dest) return fault(value, text_va);
            item.label = text;
        } else if (!get && text_va) {
            int copied = r86_window_dup_text(w->bridge, text_va, &item.label, value);
            if (copied != 1) return copied < 0 ? -1 : 1;
        }
    }
    *value = use_item(w, &item, a[1], a[2]);
    if (!get) free(item.label);
    else if (*value) {
        if (dest) store_text(dest, item.label, item.units);
        if (mask & STATE) r86_put_u32(raw + 4, item.state);
        if (mask & IMAGE) r86_put_u32(raw + 20, item.image);
        if (mask & PARAM) r86_put_u32(raw + 24, item.data);
    }
    return 1;
}

#ifndef _WIN32
static uint32_t scalar(struct R86TabState *tab, const uint32_t *a)
{
    unsigned index = a[2];
    int selected = tab->selected;
    switch (a[1]) {
    case GET_COUNT: return tab->count;
    case GET_SELECTION: return (uint32_t)selected;
    case SET_SELECTION:
        if (index != UINT32_MAX && index >= tab->count) return UINT32_MAX;
        tab->selected = (int)index;
        return (uint32_t)selected;
    case SET_SIZE: {
        uint32_t size = tab->size;
        tab->size = a[3];
        return size;
    }
    case DELETE_ALL:
        for (unsigned i = 0; i < tab->count; ++i) free(tab->items[i].label);
        tab->count = 0;
        tab->selected = -1;
        return 1;
    case DELETE_ITEM:
        if (index >= tab->count) return 0;
        free(tab->items[index].label);
        --tab->count;
        memmove(tab->items + index, tab->items + index + 1, (tab->count - index) * sizeof tab->items[0]);
        if (selected >= 0 && (unsigned)selected > index) --tab->selected;
        else if (selected >= 0 && (unsigned)selected == index) tab->selected = -1;
        return 1;
    default: return 0;
    }
}
#endif

int r86_window_tab(R86Window *w, const uint32_t *a, uint32_t *value)
{
    switch (a[1]) {
    case GET_ITEM: case SET_ITEM: case INSERT_ITEM:
    case GET_COUNT: case DELETE_ITEM: case DELETE_ALL: case GET_SELECTION: case SET_SELECTION: case SET_SIZE:
        break;
    default:
        return 0;
    }
#ifndef _WIN32
    if (!w->tab) {
        w->tab = calloc(1, sizeof *w->tab);
        if (!w->tab) {
            if (a[1] == INSERT_ITEM || a[1] == SET_SELECTION || a[1] == GET_SELECTION) *value = UINT32_MAX;
            return 1;
        }
        w->tab->selected = -1;
    }
#endif
    if (a[1] == GET_ITEM || a[1] == SET_ITEM || a[1] == INSERT_ITEM) return tab_item(w, a, value);
#ifdef _WIN32
    *value = (uint32_t)SendMessageW(w->host.window, a[1], (WPARAM)(intptr_t)(int32_t)a[2], (LPARAM)(int32_t)a[3]);
#else
    *value = scalar(w->tab, a);
#endif
    return 1;
}
