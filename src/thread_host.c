#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "thread_host.h"
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
struct R86ThreadGate { CRITICAL_SECTION native; };
typedef HANDLE HostThread;
#else
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
struct R86ThreadGate { pthread_mutex_t native; };
typedef pthread_t HostThread;
#endif

struct R86HostWorker {
    HostThread native;
    void (*entry)(void *);
    void *arg;
};

R86ThreadGate *r86_thread_gate_create(void)
{
    R86ThreadGate *gate = malloc(sizeof *gate);
    if (!gate) return NULL;
#ifdef _WIN32
    if (!InitializeCriticalSectionEx(&gate->native, 0, 0)) { free(gate); return NULL; }
#else
    if (pthread_mutex_init(&gate->native, NULL)) { free(gate); return NULL; }
#endif
    return gate;
}

void r86_thread_gate_lock(R86ThreadGate *gate)
{
#ifdef _WIN32
    EnterCriticalSection(&gate->native);
#else
    pthread_mutex_lock(&gate->native);
#endif
}

void r86_thread_gate_unlock(R86ThreadGate *gate)
{
#ifdef _WIN32
    LeaveCriticalSection(&gate->native);
#else
    pthread_mutex_unlock(&gate->native);
#endif
}

void r86_thread_gate_close(R86ThreadGate *gate)
{
#ifdef _WIN32
    DeleteCriticalSection(&gate->native);
#else
    pthread_mutex_destroy(&gate->native);
#endif
    free(gate);
}

#ifdef _WIN32
static unsigned __stdcall start(void *arg)
#else
static void *start(void *arg)
#endif
{
    R86HostWorker *worker = arg;
    worker->entry(worker->arg);
    return 0;
}

R86HostWorker *r86_thread_host_start(void (*entry)(void *), void *arg)
{
    R86HostWorker *worker = malloc(sizeof *worker);
    if (!worker) return NULL;
    worker->entry = entry;
    worker->arg = arg;
#ifdef _WIN32
    worker->native = (HANDLE)_beginthreadex(NULL, 0, start, worker, 0, NULL);
    if (worker->native) return worker;
#else
    if (!pthread_create(&worker->native, NULL, start, worker)) return worker;
#endif
    free(worker);
    return NULL;
}

void r86_thread_host_join(R86HostWorker *worker)
{
    if (!worker) return;
#ifdef _WIN32
    WaitForSingleObject(worker->native, INFINITE);
    CloseHandle(worker->native);
#else
    pthread_join(worker->native, NULL);
#endif
    free(worker);
}

void r86_thread_host_sleep(uint32_t milliseconds)
{
#ifdef _WIN32
    Sleep(milliseconds);
#else
    if (!milliseconds) { sched_yield(); return; }
    struct timespec elapsed = {milliseconds / 1000, (long)(milliseconds % 1000) * 1000000};
    while (nanosleep(&elapsed, &elapsed) && errno == EINTR) {}
#endif
}

uint64_t r86_thread_host_now(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec when = {0};
    clock_gettime(CLOCK_MONOTONIC, &when);
    return (uint64_t)when.tv_sec * 1000 + (unsigned long)when.tv_nsec / 1000000;
#endif
}
