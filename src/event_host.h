#ifndef RIFT86_EVENT_HOST_H
#define RIFT86_EVENT_HOST_H

#include <stdbool.h>
#include <stdint.h>

enum { R86_EVENT_NAME_UNITS = 261, R86_WAIT_MAX_HANDLES = 64 };
#define R86_WAIT_FAILED UINT32_MAX

typedef union {
    char ansi[R86_EVENT_NAME_UNITS];
    uint16_t wide[R86_EVENT_NAME_UNITS];
} R86EventName;

typedef struct {
    const R86EventName *name;
    bool wide, manual, signaled, open, inherit;
    uint32_t access;
} R86EventRequest;

typedef struct {
    uintptr_t handles[R86_WAIT_MAX_HANDLES];
    unsigned count;
    uint32_t timeout;
    bool all, alertable;
} R86EventWait;

typedef struct { struct R86LocalEvent *events; } R86EventHost;

uintptr_t r86_event_host_open(R86EventHost *host, const R86EventRequest *request, uint32_t *error);
uint32_t r86_event_host_signal(uintptr_t handle, bool signaled);
uint32_t r86_event_host_wait(const R86EventWait *wait, uint32_t *error);
uint32_t r86_event_host_close(R86EventHost *host, uintptr_t handle);

#endif
