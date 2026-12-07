#include "process.h"

#include <stdlib.h>
#include <string.h>

typedef enum { PROCESS_HEAP, VIRTUAL_PAGES, LOCAL_BLOCK } AllocationKind;

struct R86Allocation {
    uint32_t va, size;
    AllocationKind kind;
    R86Allocation *next;
};

void r86_put_u32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(v >> (8 * i));
}

uint8_t *r86_process_span(const R86Process *p, uint32_t va, size_t count, int writable)
{
    const R86PeImage *image = p->image;
    if (!va || va < image->base)
        return NULL;
    size_t off = va - image->base;
    if (off >= image->size || count > image->size - off)
        return NULL;
    if (writable && count && off < image->code_rva + image->code_size &&
        off + count > image->code_rva)
        return NULL;
    if (writable && count && image->cfg_slot) {
        size_t slot = image->cfg_slot - image->base;
        if (off < slot + 4 && slot < off + count) return NULL;
    }
    return image->bytes + off;
}

static R86Allocation **lookup(R86Process *p, uint32_t va)
{
    R86Allocation **link = &p->allocations;
    while (*link && (*link)->va < va)
        link = &(*link)->next;
    return link;
}

static uint32_t allocate(R86Process *p, uint32_t size, AllocationKind kind)
{
    uint32_t mask = kind == VIRTUAL_PAGES ? 65535 : 15;
    if (!size) size = 1;
    uint32_t limit = p->crt + p->image->process_size;
    uint64_t start = p->crt + R86_CRT_STATIC_BYTES;
    R86Allocation **link = &p->allocations;
    for (;;) {
        start = (start + mask) & ~(uint64_t)mask;
        uint32_t end = *link ? (*link)->va : limit;
        if (start + size <= end)
            break;
        if (!*link)
            return 0;
        start = (uint64_t)(*link)->va + (*link)->size;
        link = &(*link)->next;
    }
    R86Allocation *block = malloc(sizeof *block);
    if (!block) return 0;
    *block = (R86Allocation){(uint32_t)start, size, kind, *link};
    *link = block;
    return block->va;
}

static int release(R86Process *p, uint32_t va, AllocationKind kind)
{
    if (!va) return 1;
    R86Allocation **link = lookup(p, va);
    R86Allocation *block = *link;
    if (!block || block->va != va || block->kind != kind) return 0;
    *link = block->next;
    free(block);
    return 1;
}

uint32_t r86_process_alloc(R86Process *p, uint32_t size)
{
    return allocate(p, size, PROCESS_HEAP);
}

int r86_process_free(R86Process *p, uint32_t va)
{
    return release(p, va, PROCESS_HEAP);
}

uint32_t r86_process_alloc_local(R86Process *p, uint32_t size)
{
    return allocate(p, size, LOCAL_BLOCK);
}

int r86_process_free_local(R86Process *p, uint32_t va)
{
    return release(p, va, LOCAL_BLOCK);
}

/* Free spans usable by the 16-byte-aligned process allocator. Page-aligned
 * reservations leave gaps which smaller allocations can still occupy. */
uint32_t r86_process_available(const R86Process *p)
{
    uint64_t limit = (uint64_t)p->crt + p->image->process_size;
    uint64_t cursor = (uint64_t)p->crt + R86_CRT_STATIC_BYTES;
    uint32_t free_bytes = 0;
    for (const R86Allocation *block = p->allocations; ; block = block->next) {
        uint64_t aligned = (cursor + 15) & ~UINT64_C(15);
        uint64_t end = block ? block->va : limit;
        if (end > aligned)
            free_bytes += (uint32_t)(end - aligned);
        if (!block) return free_bytes;
        cursor = (uint64_t)block->va + block->size;
    }
}

uint32_t r86_process_alloc_pages(R86Process *p, uint32_t bytes)
{
    if (!bytes || bytes > UINT32_MAX - 4095)
        return 0;
    uint32_t size = (bytes + 4095) & ~UINT32_C(4095);
    uint32_t va = allocate(p, size, VIRTUAL_PAGES);
    if (va)
        memset(p->image->bytes + (va - p->image->base), 0, size);
    return va;
}

int r86_process_free_pages(R86Process *p, uint32_t va)
{
    return va && release(p, va, VIRTUAL_PAGES);
}

uint32_t r86_process_realloc(R86Process *p, uint32_t va, uint32_t size)
{
    if (!va) return r86_process_alloc(p, size);
    R86Allocation *old = *lookup(p, va);
    if (!old || old->va != va || old->kind != PROCESS_HEAP) return 0;
    if (!size) {
        r86_process_free(p, va);
        return 0;
    }
    uint32_t limit = old->next ? old->next->va : p->crt + p->image->process_size;
    if (size <= limit - va) {
        old->size = size;
        return va;
    }
    uint32_t next = r86_process_alloc(p, size);
    if (next) {
        uint8_t *ram = p->image->bytes;
        memcpy(ram + (next - p->image->base), ram + (va - p->image->base), old->size);
        r86_process_free(p, va);
    }
    return next;
}

void r86_process_close(R86Process *p)
{
    while (p->allocations) {
        R86Allocation *next = p->allocations->next;
        free(p->allocations);
        p->allocations = next;
    }
}
