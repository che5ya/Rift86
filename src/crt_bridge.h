#ifndef RIFT86_CRT_BRIDGE_H
#define RIFT86_CRT_BRIDGE_H

#include "process.h"
#include "rift86.h"

typedef struct {
    R86Process *process;
    const R86PeImage *image;
    uint32_t app_type, matherr, fp_control;
    uint32_t *onexit;
    size_t count, capacity;
    unsigned lock_depth[64]; /* Recursive CRT locks for the single guest thread. */
    unsigned cxx_lock_depth;
    R86Result callback_error;
} R86CrtBridge;

int r86_crt_init(R86CrtBridge *bridge, R86Process *process);
int r86_crt_supported(const char *name);
void r86_crt_close(R86CrtBridge *bridge);
/* All implemented function exports use i386 cdecl. The caller pops the args. */
int r86_crt_dispatch(R86CrtBridge *bridge, const char *name, uint32_t args_va,
                     uint32_t *argc, uint32_t *value);
int r86_msvcp60_dispatch(R86CrtBridge *bridge, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);

#endif
