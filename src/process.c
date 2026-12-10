#include "process.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Owner zero is the default Win32 heap. Private heaps use their handle IDs. */
enum { RUNTIME_BLOCK = 1, VIRTUAL_PAGES, LOCAL_BLOCK, ENVIRONMENT_BLOCK, MAPPING_PAGES };

struct R86Allocation {
    uint32_t va, size, owner;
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

static uint32_t footprint(uint32_t size)
{
    return size ? size : 1;
}

static R86Allocation *block_at(R86Process *p, uint32_t va, uint32_t owner)
{
    R86Allocation *block = *lookup(p, va);
    return block && block->va == va && block->owner == owner ? block : NULL;
}

static uint32_t allocate(R86Process *p, uint32_t size, uint32_t owner)
{
    uint32_t mask = owner == VIRTUAL_PAGES || owner == MAPPING_PAGES ? 65535 : 15;
    uint64_t limit = (uint64_t)p->crt + p->image->process_size;
    uint64_t start = (uint64_t)p->crt + R86_CRT_STATIC_BYTES;
    R86Allocation **link = &p->allocations;
    for (;;) {
        start = (start + mask) & ~(uint64_t)mask;
        uint64_t end = *link ? (*link)->va : limit;
        if (start + footprint(size) <= end)
            break;
        if (!*link)
            return 0;
        start = (uint64_t)(*link)->va + footprint((*link)->size);
        link = &(*link)->next;
    }
    R86Allocation *block = malloc(sizeof *block);
    if (!block) return 0;
    *block = (R86Allocation){(uint32_t)start, size, owner, *link};
    *link = block;
    return block->va;
}

static int release(R86Process *p, uint32_t va, uint32_t owner)
{
    if (!va) return 1;
    R86Allocation **link = lookup(p, va);
    R86Allocation *block = *link;
    if (!block || block->va != va || block->owner != owner) return 0;
    *link = block->next;
    free(block);
    return 1;
}

uint32_t r86_process_alloc(R86Process *p, uint32_t size)
{
    return allocate(p, footprint(size), RUNTIME_BLOCK);
}

int r86_process_free(R86Process *p, uint32_t va)
{
    return release(p, va, RUNTIME_BLOCK);
}

uint32_t r86_process_alloc_local(R86Process *p, uint32_t size)
{
    return allocate(p, footprint(size), LOCAL_BLOCK);
}

int r86_process_free_local(R86Process *p, uint32_t va)
{
    return release(p, va, LOCAL_BLOCK);
}

uint32_t r86_process_alloc_environment(R86Process *p)
{
    /* The guest starts with an empty environment. Return a fresh UTF-16 block. */
    uint32_t va = allocate(p, 4, ENVIRONMENT_BLOCK);
    if (va) r86_put_u32(p->image->bytes + (va - p->image->base), 0);
    return va;
}

int r86_process_free_environment(R86Process *p, uint32_t va)
{
    return va && release(p, va, ENVIRONMENT_BLOCK);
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
        cursor = (uint64_t)block->va + footprint(block->size);
    }
}

static uint32_t allocate_pages(R86Process *p, uint32_t bytes, uint32_t owner)
{
    if (!bytes || bytes > UINT32_MAX - 4095)
        return 0;
    uint32_t size = (bytes + 4095) & ~UINT32_C(4095);
    uint32_t va = allocate(p, size, owner);
    if (va)
        memset(p->image->bytes + (va - p->image->base), 0, size);
    return va;
}

uint32_t r86_process_alloc_pages(R86Process *p, uint32_t bytes)
{
    return allocate_pages(p, bytes, VIRTUAL_PAGES);
}

uint32_t r86_process_alloc_mapping(R86Process *p, uint32_t bytes)
{
    return allocate_pages(p, bytes, MAPPING_PAGES);
}

int r86_process_free_mapping(R86Process *p, uint32_t va)
{
    return va && release(p, va, MAPPING_PAGES);
}

int r86_process_free_pages(R86Process *p, uint32_t va)
{
    return va && release(p, va, VIRTUAL_PAGES);
}

static uint32_t resize(R86Process *p, R86Allocation *old, uint32_t size, bool in_place)
{
    uint32_t va = old->va;
    uint64_t limit = old->next ? old->next->va : (uint64_t)p->crt + p->image->process_size;
    if (footprint(size) <= limit - va) {
        old->size = size;
        return va;
    }
    if (in_place) return 0;
    uint32_t next = allocate(p, size, old->owner);
    if (next) {
        uint8_t *ram = p->image->bytes;
        memcpy(ram + (next - p->image->base), ram + (va - p->image->base), old->size);
        release(p, va, old->owner);
    }
    return next;
}

uint32_t r86_process_realloc(R86Process *p, uint32_t va, uint32_t size)
{
    if (!va) return r86_process_alloc(p, size);
    R86Allocation *old = block_at(p, va, RUNTIME_BLOCK);
    if (!old) return 0;
    if (size) return resize(p, old, size, false);
    r86_process_free(p, va);
    return 0;
}

R86Heap *r86_process_heap(R86Process *p, uint32_t handle)
{
    if (handle == R86_DEFAULT_HEAP) return &p->default_heap;
    for (R86Heap *heap = p->default_heap.next; heap; heap = heap->next)
        if (heap->handle == handle) return heap;
    return NULL;
}

uint32_t r86_heap_create(R86Process *p, uint32_t initial, uint32_t maximum)
{
    uint64_t limit = ((uint64_t)maximum + 4095) & ~UINT64_C(4095);
    uint64_t committed = ((uint64_t)footprint(initial) + 4095) & ~UINT64_C(4095);
    if (limit > UINT32_MAX || (limit && committed > limit) ||
        committed > r86_process_available(p) || p->heap_serial == 0xffffff)
        return 0;
    R86Heap *heap = malloc(sizeof *heap);
    if (!heap) return 0;
    uint32_t handle = R86_DEFAULT_HEAP + ++p->heap_serial;
    *heap = (R86Heap){.handle=handle, .limit=(uint32_t)limit, .next=p->default_heap.next};
    p->default_heap.next = heap;
    return handle;
}

int r86_heap_destroy(R86Process *p, R86Heap *heap)
{
    if (heap == &p->default_heap) return 0;
    R86Allocation **block = &p->allocations;
    while (*block) {
        R86Allocation *current = *block;
        if (current->owner != heap->handle) {
            block = &current->next;
            continue;
        }
        *block = current->next;
        free(current);
    }
    R86Heap **link = &p->default_heap.next;
    while (*link != heap) link = &(*link)->next;
    *link = heap->next;
    free(heap);
    return 1;
}

static bool heap_fits(const R86Heap *heap, uint32_t space, uint32_t used)
{
    /* The Win32 contract caps a single 32-bit non-growable heap block. */
    return !heap->limit || (space < 0x7fff8 && space <= heap->limit - used);
}

uint32_t r86_heap_alloc(R86Process *p, R86Heap *heap, uint32_t size, uint32_t flags)
{
    uint32_t space = footprint(size);
    if (!heap_fits(heap, space, heap->used)) return 0;
    uint32_t va = allocate(p, size, heap->handle);
    if (va) {
        heap->used += space;
        if (flags & R86_HEAP_ZERO_MEMORY)
            memset(p->image->bytes + (va - p->image->base), 0, space);
    }
    return va;
}

uint32_t r86_heap_realloc(R86Process *p, R86Heap *heap, uint32_t va, uint32_t size, uint32_t flags)
{
    R86Allocation *old = block_at(p, va, heap->handle);
    if (!old) return 0;
    uint32_t before = old->size, used = heap->used - footprint(before);
    if (!heap_fits(heap, footprint(size), used)) return 0;
    uint32_t address = resize(p, old, size, (flags & R86_HEAP_IN_PLACE_ONLY) != 0);
    if (address) {
        heap->used = used + footprint(size);
        if ((flags & R86_HEAP_ZERO_MEMORY) && size > before)
            memset(p->image->bytes + (address - p->image->base) + before, 0, size - before);
    }
    return address;
}

int r86_heap_free(R86Process *p, R86Heap *heap, uint32_t va)
{
    if (!va) return 1;
    R86Allocation *block = block_at(p, va, heap->handle);
    if (!block) return 0;
    heap->used -= footprint(block->size);
    return release(p, va, heap->handle);
}

uint32_t r86_heap_size(R86Process *p, const R86Heap *heap, uint32_t va)
{
    const R86Allocation *block = block_at(p, va, heap->handle);
    return block ? block->size : UINT32_MAX;
}

void r86_process_close(R86Process *p)
{
    while (p->allocations) {
        R86Allocation *next = p->allocations->next;
        free(p->allocations);
        p->allocations = next;
    }
    while (p->default_heap.next) {
        R86Heap *heap = p->default_heap.next;
        p->default_heap.next = heap->next;
        free(heap);
    }
    p->default_heap.used = 0;
}
