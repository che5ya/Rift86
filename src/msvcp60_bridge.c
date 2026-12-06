/* Visual C++ 6 x86 thiscall carries the object address in ECX. This runner
 * has one guest thread per process. Its C++ runtime lock is recursive. */
#include "crt_bridge.h"
#include "msvcp60_string.h"
#include "win86_adapter.h"

#include <limits.h>
#include <stdbool.h>
#include <string.h>

int r86_msvcp60_dispatch(R86CrtBridge *bridge, const char *name, uint32_t args_va,
                         uint32_t *argc, uint32_t *value)
{
    bool constructing = !strcmp(name, "??0_Lockit@std@@QAE@XZ");
    if (!constructing && strcmp(name, "??1_Lockit@std@@QAE@XZ"))
        return r86_msvcp60_string(bridge->process, name, args_va, argc, value);
    uint32_t self = r86_win86_import_ecx();
    if (!r86_process_span(bridge->process, self, 1, 1) ||
        (constructing ? bridge->cxx_lock_depth == UINT_MAX : !bridge->cxx_lock_depth)) {
        *value = self;
        return -1;
    }
    *argc = 0; /* Neither member has explicit stack arguments. */
    if (constructing) ++bridge->cxx_lock_depth;
    else --bridge->cxx_lock_depth;
    *value = constructing ? self : 0;
    return 1;
}
