#ifndef RIFT86_FILE_IMPORTS_H
#define RIFT86_FILE_IMPORTS_H

#include <stdint.h>

/* Reserved guest targets written into the PE32 import address table. */
#define R86_API_CREATE_FILE_W UINT32_C(0xfffffff0)
#define R86_API_WRITE_FILE    UINT32_C(0xfffffff1)
#define R86_API_CLOSE_HANDLE  UINT32_C(0xfffffff2)

#endif
