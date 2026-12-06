#ifndef RIFT86_CRT_INTERNAL_H
#define RIFT86_CRT_INTERNAL_H

#include "crt_bridge.h"
#include "pe_bytes.h"

/* Fixed 32-bit MSVCRT layout from the public _iobuf declaration. */
enum { R86_CRT_FILE_BYTES = 32, R86_CRT_FMODE = 128, R86_CRT_COMMODE = 132,
       R86_CRT_INITENV = 136, R86_CRT_DATA_BYTES = R86_CRT_NPOS + 4 };

typedef enum {
    CRT_APP_TYPE, CRT_FMODE, CRT_COMMODE, CRT_INITENV, CRT_CONTROLFP, CRT_MATHERR,
    CRT_INITTERM, CRT_MAINARGS, CRT_ONEXIT, CRT_DLLONEXIT, CRT_LOCK, CRT_UNLOCK, CRT_MBBLEAD,
    CRT_CEXIT, CRT_EXIT, CRT_QUICK_EXIT, CRT_SORT,
    CRT_MALLOC, CRT_FREE, CRT_REALLOC, CRT_MEMSET, CRT_MEMMOVE, CRT_MEMCMP,
    CRT_STRLEN, CRT_STRCMP, CRT_STRNCMP, CRT_STRCPY, CRT_STRNCPY, CRT_STRNCAT,
    CRT_STRCHR, CRT_STRSTR, CRT_WCSCMP, CRT_WCSSTR, CRT_ABS,
    CRT_ISALNUM, CRT_ISALPHA, CRT_ISDIGIT, CRT_ISUPPER, CRT_ISLOWER, CRT_ISPUNCT,
    CRT_ISSPACE, CRT_ISCNTRL, CRT_TOLOWER, CRT_TOUPPER,
    CRT_ISATTY, CRT_OSFHANDLE, CRT_FPUTS, CRT_FPUTC, CRT_FFLUSH, CRT_FGETC
} R86CrtOperation;

typedef struct {
    R86CrtBridge *bridge;
    uint32_t args[5];
    uint32_t *value;
    R86CrtOperation op;
} R86CrtCall;

/* Return the source pointer and its size in bytes before the narrow/wide NUL. */
const uint8_t *r86_crt_text(R86CrtCall *call, uint32_t va, unsigned width, size_t *size);
static inline int r86_crt_fault(R86CrtCall *call, uint32_t address)
{
    *call->value = address;
    return -1;
}
int r86_crt_scan(R86CrtBridge *bridge, unsigned unit, uint32_t va, uint32_t *argc, uint32_t *value);
int r86_crt_sort(R86CrtCall *call);
int r86_crt_memory(R86CrtCall *call);
int r86_crt_stdio(R86CrtCall *call);

#endif
