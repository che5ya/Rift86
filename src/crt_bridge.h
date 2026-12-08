#ifndef RIFT86_CRT_BRIDGE_H
#define RIFT86_CRT_BRIDGE_H

#include "platform_bridge.h"
#include "rift86.h"

typedef struct { uint32_t owner, depth; } R86CrtLock;

typedef struct {
    R86Process *process;
    const R86PeImage *image;
    R86PlatformBridge *platform;
    uint32_t app_type, matherr, fp_control;
    uint32_t *onexit;
    size_t count, capacity;
    R86CrtLock locks[64], cxx_lock;
    R86Result callback_error;
} R86CrtBridge;

int r86_crt_init(R86CrtBridge *bridge, R86Process *process);
int r86_crt_supported(const char *name);
int r86_crt_lock(R86CrtBridge *bridge, R86CrtLock *lock, int enter);
void r86_crt_close(R86CrtBridge *bridge);
/* All implemented function exports use i386 cdecl. The caller pops the args. */
int r86_crt_dispatch(R86CrtBridge *bridge, const char *name, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);
int r86_msvcp60_dispatch(R86CrtBridge *bridge, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);

#endif
