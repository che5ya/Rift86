#ifndef RIFT86_THREAD_MEMORY_H
#define RIFT86_THREAD_MEMORY_H
#include "process.h"

typedef struct {
    uint32_t teb, vector, storage, stack, stack_bytes;
} R86ThreadMemory;

int r86_thread_memory_prepare(R86Process *p, R86ThreadMemory *memory, uint32_t stack_bytes);
int r86_thread_memory_bind(const R86ThreadMemory *memory);
void r86_thread_memory_release(R86Process *p, R86ThreadMemory *memory);
#endif
