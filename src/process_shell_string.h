#ifndef RIFT86_PROCESS_SHELL_STRING_H
#define RIFT86_PROCESS_SHELL_STRING_H

#include "process.h"

int r86_shell_string_supported(const char *name);
int r86_shell_string_dispatch(R86Process *process, const char *name, uint32_t args_va,
                              uint32_t *argc, uint32_t *value);

#endif
