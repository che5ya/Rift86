#ifndef RIFT86_WINDOW_IMPORTS_H
#define RIFT86_WINDOW_IMPORTS_H

#include <stdint.h>

/* Guest import identifiers in the reserved range above the image and stack. */
#define R86_API_REGISTER_CLASS_W   UINT32_C(0xfffffff3)
#define R86_API_CREATE_WINDOW_EX_W UINT32_C(0xfffffff4)
#define R86_API_SEND_MESSAGE_W     UINT32_C(0xfffffff5)
#define R86_API_DESTROY_WINDOW     UINT32_C(0xfffffff6)
#define R86_API_UNREGISTER_CLASS_W UINT32_C(0xfffffff7)

#endif
