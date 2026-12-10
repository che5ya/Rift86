/* Only window timers that deliver WM_TIMER through the guest queue. */
#include "window_internal.h"

#include <stdlib.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

typedef struct R86Timer {
    uint32_t id, native_id;
    struct R86Timer *next;
} R86Timer;

static int arm(R86Window *w, uint32_t native, uint32_t delay)
{
#ifdef _WIN32
    return SetTimer(w->host.window, native, delay, NULL) != 0;
#else
    (void)w; (void)native; (void)delay;
    return 1; /* The headless window model tracks registrations for lifecycle tests. */
#endif
}

static uint32_t set_timer(R86Window *w, R86Timer **link, uint32_t id, uint32_t delay)
{
    if (*link) return arm(w, (*link)->native_id, delay) ? (id ? id : 1) : 0;
    if (w->bridge->next_timer == UINT32_C(0x70000000)) return 0;
    R86Timer *timer = malloc(sizeof *timer);
    if (!timer) return 0;
    if (!w->bridge->next_timer) w->bridge->next_timer = UINT32_C(0x68000000);
    uint32_t native = w->bridge->next_timer++;
    if (!arm(w, native, delay)) { free(timer); return 0; }
    *timer = (R86Timer){.id = id, .native_id = native};
    *link = timer;
    return id ? id : 1;
}

static uint32_t kill_timer(R86Window *w, R86Timer **link)
{
    R86Timer *timer = *link;
    if (!timer) return 0;
#ifdef _WIN32
    if (!KillTimer(w->host.window, timer->native_id)) return 0;
#else
    (void)w;
#endif
    *link = timer->next;
    free(timer);
    return 1;
}

uint32_t r86_window_timer(R86WindowBridge *b, const uint32_t *args, int start)
{
    R86Window *w = r86_window_lookup(b, args[0]);
    if (!w || !w->wc || (start && (w->destroying || args[3]))) return 0;
    R86Timer **link = &w->timers;
    while (*link && (*link)->id != args[1]) link = &(*link)->next;
    return start ? set_timer(w, link, args[1], args[2]) : kill_timer(w, link);
}

int r86_window_timer_id(R86Window *w, uintptr_t native_id, uint32_t *id)
{
    for (const R86Timer *timer = w ? w->timers : NULL; timer; timer = timer->next) {
        if (timer->native_id != native_id) continue;
        *id = timer->id;
        return 1;
    }
    return 0;
}

void r86_window_timers_close(R86Window *w)
{
    while (w->timers) {
        R86Timer *timer = w->timers;
        w->timers = timer->next;
#ifdef _WIN32
        if (r86_window_host_live(&w->host)) KillTimer(w->host.window, timer->native_id);
#endif
        free(timer);
    }
}
