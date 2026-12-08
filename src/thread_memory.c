#include "thread_memory.h"
#include "win86_adapter.h"
#include <string.h>

void r86_thread_memory_release(R86Process *p, R86ThreadMemory *memory)
{
    r86_process_free(p, memory->teb);
    r86_process_free(p, memory->storage);
    r86_process_free(p, memory->vector);
    r86_process_free_pages(p, memory->stack);
    *memory = (R86ThreadMemory){0};
}

static int copy_static_tls(R86Process *p, R86ThreadMemory *memory)
{
    const R86PeTls *tls = &p->image->tls;
    if (!tls->index_rva) return 1;
    uint32_t size = tls->template_size + tls->zero_fill;
    uint32_t mask = tls->alignment - 1;
    memory->vector = r86_process_alloc(p, 4);
    memory->storage = r86_process_alloc(p, (size ? size : 1) + mask);
    if (!memory->vector || !memory->storage) return 0;
    uint32_t aligned = (memory->storage + mask) & ~mask;
    uint8_t *bytes = p->image->bytes;
    uint32_t base = p->image->base;
    uint8_t *block = bytes + (aligned - base);
    memcpy(block, bytes + tls->template_rva, tls->template_size);
    memset(block + tls->template_size, 0, tls->zero_fill);
    r86_put_u32(bytes + (memory->vector - base), aligned);
    return 1;
}

int r86_thread_memory_prepare(R86Process *p, R86ThreadMemory *memory, uint32_t stack_bytes)
{
    memory->teb = r86_process_alloc(p, p->image->tls.index_rva ? R86_TEB_TLS_SIZE : R86_NT_TIB_SIZE);
    if (stack_bytes) memory->stack = r86_process_alloc_pages(p, stack_bytes);
    memory->stack_bytes = stack_bytes;
    if (memory->teb && (!stack_bytes || memory->stack) && copy_static_tls(p, memory)) return 1;
    r86_thread_memory_release(p, memory);
    return 0;
}

int r86_thread_memory_bind(const R86ThreadMemory *memory)
{
    if (memory->stack && !r86_win86_set_stack(memory->stack, memory->stack + memory->stack_bytes)) return 0;
    return memory->vector ? r86_win86_set_teb_tls(memory->teb, memory->vector) : r86_win86_set_tib(memory->teb);
}
