#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "event_host.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

uintptr_t r86_event_host_open(R86EventHost *host, const R86EventRequest *r, uint32_t *error)
{
    (void)host;
    const WCHAR *wide = r->name ? (const WCHAR *)r->name->wide : NULL;
    const char *ansi = r->name ? r->name->ansi : NULL;
    HANDLE handle;
    SetLastError(ERROR_SUCCESS);
    if (r->open)
        handle = r->wide ? OpenEventW(r->access, r->inherit, wide)
                         : OpenEventA(r->access, r->inherit, ansi);
    else {
        SECURITY_ATTRIBUTES attributes = {sizeof attributes, NULL, r->inherit};
        handle = r->wide ? CreateEventW(&attributes, r->manual, r->signaled, wide)
                         : CreateEventA(&attributes, r->manual, r->signaled, ansi);
    }
    if (!handle || !r->open) *error = GetLastError();
    return (uintptr_t)handle;
}

uint32_t r86_event_host_signal(uintptr_t handle, bool signaled)
{
    BOOL ok = signaled ? SetEvent((HANDLE)handle) : ResetEvent((HANDLE)handle);
    return ok ? 0 : GetLastError();
}

uint32_t r86_event_host_wait(const R86EventWait *wait, uint32_t *error)
{
    HANDLE handles[R86_WAIT_MAX_HANDLES];
    for (unsigned i = 0; i < wait->count; ++i)
        handles[i] = (HANDLE)wait->handles[i];
    DWORD result = WaitForMultipleObjectsEx(wait->count, handles, wait->all, wait->timeout, wait->alertable);
    if (result == WAIT_FAILED) *error = GetLastError();
    return result;
}

uint32_t r86_event_host_close(R86EventHost *host, uintptr_t handle)
{
    (void)host;
    return CloseHandle((HANDLE)handle) ? 0 : GetLastError();
}
#else
#include <errno.h>
#include <iconv.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { MODIFY = 2, SYNCHRONIZE = 0x100000, ALL_ACCESS = 0x1f0003 };

typedef struct R86LocalEvent {
    unsigned refs;
    bool manual, signaled;
    R86EventName name;
    struct R86LocalEvent *next;
} R86LocalEvent;

typedef struct {
    R86LocalEvent *event;
    uint32_t access;
} R86LocalEventHandle;

static bool normalize_name(const R86EventRequest *r, R86EventName *name)
{
    if (!r->name) return true;
    if (r->wide) { *name = *r->name; return true; }
    iconv_t converter = iconv_open("UTF-16LE", "WINDOWS-1252");
    if (converter == (iconv_t)-1) return false;
    char *in = (char *)r->name->ansi, *out = (char *)name->wide;
    size_t input = strlen(in), output = sizeof name->wide;
    size_t result = iconv(converter, &in, &input, &out, &output);
    iconv_close(converter);
    return result != (size_t)-1;
}

static R86LocalEvent *find_event(const R86EventHost *host, const R86EventName *name)
{
    if (!name->wide[0]) return NULL;
    for (R86LocalEvent *event = host->events; event; event = event->next)
        if (!memcmp(event->name.wide, name->wide, sizeof name->wide)) return event;
    return NULL;
}

uintptr_t r86_event_host_open(R86EventHost *host, const R86EventRequest *r, uint32_t *error)
{
    R86EventName name = {.wide = {0}};
    if (!normalize_name(r, &name)) { *error = 123; return 0; }
    R86LocalEvent *event = find_event(host, &name);
    if (r->open && !event) { *error = 2; return 0; }
    uint32_t access = r->open ? r->access : ALL_ACCESS;
    if (access & ~(uint32_t)ALL_ACCESS) { *error = 5; return 0; }
    R86LocalEventHandle *h = malloc(sizeof *h);
    if (!h) { *error = 8; return 0; }
    if (event) {
        if (!r->open) *error = 183;
    } else {
        event = malloc(sizeof *event);
        if (!event) { free(h); *error = 8; return 0; }
        *event = (R86LocalEvent){.manual = r->manual, .signaled = r->signaled,
                                .name = name, .next = host->events};
        host->events = event;
    }
    ++event->refs;
    *h = (R86LocalEventHandle){event, access};
    return (uintptr_t)h;
}

uint32_t r86_event_host_signal(uintptr_t handle, bool signaled)
{
    R86LocalEventHandle *h = (R86LocalEventHandle *)handle;
    if (!(h->access & MODIFY)) return 5;
    h->event->signaled = signaled;
    return 0;
}

static uint32_t timed_out(uint32_t timeout, uint32_t *error)
{
    if (timeout == UINT32_MAX) { *error = 50; return R86_WAIT_FAILED; }
    struct timespec remaining = {timeout / 1000, (long)(timeout % 1000) * 1000000};
    if (timeout) {
        while (nanosleep(&remaining, &remaining) && errno == EINTR) {}
    }
    return 258;
}

uint32_t r86_event_host_wait(const R86EventWait *wait, uint32_t *error)
{
    R86LocalEvent *events[R86_WAIT_MAX_HANDLES];
    for (unsigned i = 0; i < wait->count; ++i) {
        R86LocalEventHandle *h = (R86LocalEventHandle *)wait->handles[i];
        if (!(h->access & SYNCHRONIZE)) { *error = 5; return R86_WAIT_FAILED; }
        events[i] = h->event;
    }
    unsigned ready = 0, first = wait->count;
    for (unsigned i = 0; i < wait->count; ++i) {
        if (!events[i]->signaled) continue;
        if (!ready++) first = i;
    }
    if (wait->all ? ready != wait->count : ready == 0) return timed_out(wait->timeout, error);
    if (!wait->all) {
        if (!events[first]->manual) events[first]->signaled = false;
        return first;
    }
    for (unsigned i = 0; i < wait->count; ++i)
        if (!events[i]->manual) events[i]->signaled = false;
    return 0;
}

uint32_t r86_event_host_close(R86EventHost *host, uintptr_t handle)
{
    R86LocalEventHandle *h = (R86LocalEventHandle *)handle;
    if (!--h->event->refs) {
        R86LocalEvent **link = &host->events;
        while (*link != h->event) link = &(*link)->next;
        *link = h->event->next;
        free(h->event);
    }
    free(h);
    return 0;
}
#endif
