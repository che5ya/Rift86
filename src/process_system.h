#ifndef RIFT86_PROCESS_SYSTEM_H
#define RIFT86_PROCESS_SYSTEM_H
#include "platform_internal.h"

void r86_process_system_start(R86PlatformBridge *bridge);
uint32_t r86_process_system(R86PlatformCall *call);
uint64_t r86_platform_wall_filetime(void);
#endif
