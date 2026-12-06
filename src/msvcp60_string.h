#ifndef RIFT86_MSVCP60_STRING_H
#define RIFT86_MSVCP60_STRING_H
#include "process.h"

int r86_msvcp60_string(R86Process *process, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value);
#endif
