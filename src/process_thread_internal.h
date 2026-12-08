#ifndef RIFT86_PROCESS_THREAD_INTERNAL_H
#define RIFT86_PROCESS_THREAD_INTERNAL_H
#include "process_thread.h"

#define R86_THREAD_BASE UINT32_C(0x7a000000)
#define R86_THREAD_SERIAL UINT32_C(0x00ffffff)
#define R86_CURRENT_THREAD UINT32_C(0xfffffffe)

typedef struct {
    uint32_t stack_bytes, proc, arg;
    bool suspended;
} R86ThreadRequest;

R86GuestThread *r86_thread_lookup(R86ThreadBridge *bridge, uint32_t handle);
R86GuestThread *r86_thread_create(R86ThreadBridge *bridge, const R86ThreadRequest *request);
bool r86_thread_resume(R86GuestThread *thread);
void r86_thread_reap(R86ThreadBridge *bridge);

#endif
