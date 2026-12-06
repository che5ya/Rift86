#ifndef RIFT86_PROCESS_FIND_HOST_H
#define RIFT86_PROCESS_FIND_HOST_H

#include "platform_path.h"

typedef struct R86FindCursor R86FindCursor;
typedef struct {
    uint32_t attributes;
    uint64_t created, accessed, written, size;
    uint16_t name[R86_PATH_UNITS], alternate[14];
} R86FindEntry;

uint32_t r86_find_host_open(const R86GuestPath *directory, R86FindCursor **out);
uint32_t r86_find_host_next(R86FindCursor *cursor, R86FindEntry *entry);
void r86_find_host_close(R86FindCursor *cursor);
bool r86_find_unit_equal(R86FindCursor *cursor, uint16_t a, uint16_t b);
#endif
