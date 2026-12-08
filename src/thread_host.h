#ifndef RIFT86_THREAD_HOST_H
#define RIFT86_THREAD_HOST_H
#include <stdint.h>

typedef struct R86ThreadGate R86ThreadGate;
typedef struct R86HostWorker R86HostWorker;

R86ThreadGate *r86_thread_gate_create(void);
void r86_thread_gate_lock(R86ThreadGate *gate);
void r86_thread_gate_unlock(R86ThreadGate *gate);
void r86_thread_gate_close(R86ThreadGate *gate);
R86HostWorker *r86_thread_host_start(void (*entry)(void *), void *arg);
void r86_thread_host_join(R86HostWorker *worker);
void r86_thread_host_sleep(uint32_t milliseconds);
uint64_t r86_thread_host_now(void);

#endif
