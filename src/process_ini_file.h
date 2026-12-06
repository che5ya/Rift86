#ifndef RIFT86_PROCESS_INI_FILE_H
#define RIFT86_PROCESS_INI_FILE_H

#include "platform_internal.h"

typedef struct { uint16_t *text; size_t units; } R86IniFile;
/* Open only guest-visible disk files. Caller frees file->text when nonnull. */
uint32_t r86_ini_file(R86PlatformCall *call, uint32_t path_va, R86IniFile *file);
#endif
