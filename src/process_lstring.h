#ifndef RIFT86_PROCESS_LSTRING_H
#define RIFT86_PROCESS_LSTRING_H

#include "process.h"

int r86_lstring_supported(const char *name);
int r86_lstring_dispatch(R86Process *process, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value);

#endif
