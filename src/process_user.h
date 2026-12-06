#ifndef RIFT86_PROCESS_USER_H
#define RIFT86_PROCESS_USER_H

#include "process.h"

/* USER32 process-mode text routines. A return of -1 puts the fault VA in value. */
int r86_user_supported(const char *name);
int r86_user_dispatch(R86Process *process, const char *name, uint32_t args_va,
                      uint32_t *argc, uint32_t *value);

#endif
