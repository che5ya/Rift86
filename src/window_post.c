/* Posted guest messages carry only guest window identifiers and DWORDs. */
#include "window_internal.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { POST_LIMIT = 10000 };

typedef struct Posted {
    uint32_t fields[4];
    struct Posted *next;
} Posted;

static void remove_post(R86PostedQueue *q, Posted **link)
{
    Posted *record = *link;
    *link = record->next;
    if (!*link) q->tail = link;
    --q->count;
    free(record);
}

void r86_window_posts_forget(R86PostedQueue *q, uint32_t hwnd)
{
    for (Posted **link = &q->posts; *link;) {
        if (!hwnd || (*link)->fields[0] == hwnd) remove_post(q, link);
        else link = &(*link)->next;
    }
}

uint32_t r86_window_post(R86WindowBridge *b, R86PostedQueue *q, const uint32_t *a)
{
    R86Window *w = r86_window_find(b, a[0]);
    uint32_t message = a[1];
    bool allowed = (message >= 0x400 && message <= 0xbfff) ||
                   (message == 0x111 && !a[3] && a[2] <= 0x1ffff) ||
                   (message == 0x10 && !a[2] && !a[3]);
    if (!w || !w->wc || w->destroying || !allowed || q->count == POST_LIMIT) {
        if (b->trace)
            fprintf(stderr, "stage=queue status=post-rejected window=0x%08x message=0x%04x\n",
                    (unsigned)a[0], (unsigned)message);
        return 0;
    }
    Posted *record = malloc(sizeof *record);
    if (!record) return 0;
    *record = (Posted){.fields = {a[0], a[1], a[2], a[3]}};
    if (!q->tail) q->tail = &q->posts;
    *q->tail = record;
    q->tail = &record->next;
    ++q->count;
    return 1;
}

static bool within_filter(R86Window *window, uint32_t filter)
{
    for (; window; window = r86_window_lookup(window->bridge, window->parent)) {
        if (window->hwnd == filter) return true;
        if (!(window->style & UINT32_C(0x40000000))) break;
    }
    return false;
}

static bool is_post_match(R86Window *w, const Posted *record, const uint32_t *a)
{
    uint32_t message = record->fields[1];
    return r86_window_host_live(&w->host) && (!a[1] || within_filter(w, a[1])) &&
           ((!a[2] && !a[3]) || (message >= a[2] && message <= a[3]));
}

int r86_window_take_post(R86WindowBridge *b, R86PostedQueue *q, const uint32_t *a, int remove, uint32_t *fields)
{
    for (Posted **link = &q->posts; *link;) {
        Posted *record = *link;
        R86Window *w = r86_window_find(b, record->fields[0]);
        if (!w) { remove_post(q, link); continue; }
        if (is_post_match(w, record, a)) {
            memcpy(fields, record->fields, sizeof record->fields);
            if (remove) remove_post(q, link);
            return true;
        }
        link = &record->next;
    }
    return false;
}
