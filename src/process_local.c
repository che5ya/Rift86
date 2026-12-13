/* The Notepad2 imports follow Win86emu's kernel32_stub stdcall declarations.
 * Memory and moveable handles belong to this guest process's address space. */
#include "process_local.h"
#include "pe_bytes.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

struct R86LocalBlock {
    R86LocalBlock *next;
    uint32_t base, handle, data, size, locks;
    bool global, moveable, clipboard_owned;
};

typedef enum { ALLOCATE, RELEASE, SIZE, LOCK, UNLOCK } Operation;
typedef struct { const char *name; Operation op; bool global; } Export;
static const Export exports[] = {
    {"GlobalAlloc", ALLOCATE, true}, {"GlobalFree", RELEASE, true}, {"GlobalSize", SIZE, true},
    {"GlobalLock", LOCK, true}, {"GlobalUnlock", UNLOCK, true},
    {"LocalAlloc", ALLOCATE, false}, {"LocalFree", RELEASE, false}, {"LocalSize", SIZE, false}
};

static const Export *lookup(const char *name)
{
    for (size_t i = 0; i < sizeof exports / sizeof exports[0]; ++i)
        if (!strcmp(name, exports[i].name)) return &exports[i];
    return NULL;
}

int r86_local_supported(const char *name)
{
    return lookup(name) != NULL;
}

static uint32_t failed(R86LocalBridge *b, uint32_t error)
{
    b->platform->last_error = error;
    return 0;
}

static uint32_t allocate(R86LocalBridge *b, bool global, uint32_t flags, uint32_t bytes)
{
    const unsigned moveable_flag = 0x02, zero_init = 0x40;
    if (flags & ~(zero_init | moveable_flag)) return failed(b, 87);
    bool moveable = (flags & moveable_flag) != 0;
    /* Keep a stable, opaque guest handle before the 16-byte-aligned data.
     * Fixed handles are the guest data address. An empty moveable object has
     * a handle and no data (the Win32 discarded state). */
    uint32_t prefix = moveable ? 16 : 0;
    if (bytes > UINT32_MAX - 7 - prefix) return failed(b, 8);
    uint32_t size = (bytes + 7) & ~UINT32_C(7);
    if (!moveable && !size) size = 8;
    R86LocalBlock *block = malloc(sizeof *block);
    if (!block) return failed(b, 8);
    R86Process *p = b->platform->process;
    uint32_t base = r86_process_alloc_local(p, size + prefix);
    if (!base) {
        free(block);
        return failed(b, 8);
    }
    uint32_t data = size ? base + prefix : 0;
    if (flags & zero_init)
        memset(p->image->bytes + (base - p->image->base), 0, prefix + size);
    *block = (R86LocalBlock){.next = b->blocks, .base = base, .handle = base + (moveable ? 4u : 0u),
                             .data = data, .size = size, .global = global, .moveable = moveable};
    b->blocks = block;
    return block->handle;
}

uint32_t r86_local_alloc_fixed(R86LocalBridge *bridge, uint32_t bytes)
{
    return allocate(bridge, false, 0, bytes);
}

static void release(R86LocalBridge *b, R86LocalBlock **slot)
{
    R86LocalBlock *block = *slot;
    *slot = block->next;
    r86_process_free_local(b->platform->process, block->base);
    free(block);
}

static R86LocalBlock **find_block(R86LocalBridge *b, uint32_t handle, bool global)
{
    R86LocalBlock **slot = &b->blocks;
    while (*slot && ((*slot)->handle != handle || (*slot)->global != global)) slot = &(*slot)->next;
    return slot;
}

uint8_t *r86_local_clipboard_span(R86LocalBridge *b, uint32_t handle, uint32_t *bytes)
{
    R86LocalBlock *block = *find_block(b, handle, true);
    if (!block || !block->moveable || !block->data) return NULL;
    *bytes = block->size;
    return r86_process_span(b->platform->process, block->data, block->size, 1);
}

uint32_t r86_local_clipboard_copy(R86LocalBridge *b, const void *data, uint32_t bytes)
{
    uint32_t handle = allocate(b, true, 0x42, bytes);
    if (!handle) return 0;
    R86LocalBlock **slot = find_block(b, handle, true);
    void *out = r86_process_span(b->platform->process, (*slot)->data, bytes, 1);
    if (!out) { release(b, slot); return failed(b, 8); }
    memcpy(out, data, bytes);
    (*slot)->clipboard_owned = true;
    return handle;
}

void r86_local_clipboard_adopt(R86LocalBridge *b, uint32_t handle)
{
    R86LocalBlock *block = *find_block(b, handle, true);
    if (block) block->clipboard_owned = true;
}

void r86_local_clipboard_release(R86LocalBridge *b, uint32_t handle)
{
    R86LocalBlock **slot = find_block(b, handle, true);
    if (*slot && (*slot)->clipboard_owned) release(b, slot);
}

void r86_local_close(R86LocalBridge *b)
{
    while (b->blocks) release(b, &b->blocks);
}

static uint32_t lock_block(R86LocalBridge *b, R86LocalBlock *block)
{
    if (!block->data) return failed(b, 157); /* ERROR_DISCARDED */
    if (block->moveable) {
        if (block->locks == UINT32_MAX) return failed(b, 8);
        ++block->locks;
    }
    return block->data;
}

static uint32_t unlock_block(R86LocalBridge *b, R86LocalBlock *block)
{
    if (!block->moveable) return 1; /* Fixed blocks always have a zero lock count. */
    if (!block->locks) return failed(b, 158); /* ERROR_NOT_LOCKED */
    if (--block->locks) return 1;
    b->platform->last_error = 0; /* Final unlock returns FALSE and NO_ERROR. */
    return 0;
}

static uint32_t existing(R86LocalBridge *b, const Export *api, uint32_t handle)
{
    if (!handle && api->op == RELEASE) return 0;
    R86LocalBlock **slot = find_block(b, handle, api->global);
    if (!*slot) {
        b->platform->last_error = 6;
        return api->op == RELEASE ? handle : 0;
    }
    switch (api->op) {
    case SIZE: return (*slot)->size;
    case LOCK: return lock_block(b, *slot);
    case UNLOCK: return unlock_block(b, *slot);
    default: /* LocalFree and GlobalFree can both free locked blocks. */
        if ((*slot)->clipboard_owned) { b->platform->last_error = 6; return handle; }
        release(b, slot);
        return 0;
    }
}

int r86_local_dispatch(R86LocalBridge *b, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value)
{
    const Export *api = lookup(name);
    if (!api) return 0;
    uint32_t words = api->op == ALLOCATE ? 2 : 1;
    const uint8_t *args = r86_process_span(b->platform->process, args_va, words * 4, 0);
    if (!args || *argc < words) {
        *value = args_va;
        return -1;
    }
    *argc = words;
    if (api->op == ALLOCATE)
        *value = allocate(b, api->global, pe_u32(args), pe_u32(args + 4));
    else
        *value = existing(b, api, pe_u32(args));
    return 1;
}
