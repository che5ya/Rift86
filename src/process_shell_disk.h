#ifndef RIFT86_PROCESS_SHELL_DISK_H
#define RIFT86_PROCESS_SHELL_DISK_H
#include "process_local.h"

int r86_shell_file_supported(const char *name);
int r86_shell_file_dispatch(R86LocalBridge *local, const char *name, uint32_t args_va,
                            uint32_t *argc, uint32_t *value);
#endif
