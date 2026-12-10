#ifndef RIFT86_PROCESS_THREAD_H
#define RIFT86_PROCESS_THREAD_H
#include "event_host.h"
#include "platform_bridge.h"
#include "thread_host.h"
#include "thread_memory.h"
#include "rift86.h"

typedef struct R86ThreadBridge R86ThreadBridge;
typedef struct R86GuestThread {
    R86ThreadBridge *bridge;
    struct R86GuestThread *next;
    R86HostWorker *native;
    R86ThreadMemory memory;
    uintptr_t done_event;
    uint32_t handle, id, proc, arg, last_error, exit_code;
    uint32_t *tls;
    bool suspended, done, closed;
} R86GuestThread;

struct R86ThreadBridge {
    R86PlatformBridge *platform;
    R86ThreadGate *gate;
    R86GuestThread initial, *current, *workers;
    R86EventHost completion;
    R86ImportHandler dispatch;
    int (*guard)(void *, uint32_t);
    void (*checkpoint)(void *);
    void *context;
    R86Result failure;
    uint32_t serial, step_limit;
    unsigned count, running;
    bool stopping, trace;
};

bool r86_threads_init(R86ThreadBridge *bridge);
void r86_threads_close(R86ThreadBridge *bridge);
int r86_threads_continue(R86ThreadBridge *bridge);
int r86_threads_pause(void *context, uint32_t milliseconds);
uintptr_t r86_threads_wait_handle(R86ThreadBridge *bridge, uint32_t handle);
bool r86_thread_supported(const char *name);
int r86_thread_dispatch(R86ThreadBridge *bridge, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);

#endif
