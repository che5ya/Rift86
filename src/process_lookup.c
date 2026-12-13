#include "process_lookup.h"
#include "process_mapping.h"
#include "crt_bridge.h"
#include "oleaut_imports.h"
#include "process_find.h"
#include "process_event.h"
#include "process_kernel.h"
#include "process_gui.h"
#include "process_icons.h"
#include "process_monitor.h"
#include "process_user.h"
#include "process_format.h"
#include "process_lstring.h"
#include "process_locale.h"
#include "process_shell.h"
#include "process_shell_disk.h"
#include "process_local.h"
#include "process_ini.h"
#include "process_folder.h"
#include "process_startup.h"
#include "process_thread.h"
#include "process_token.h"
#include "process_registry.h"
#include "process_snapshot.h"
#include "platform_internal.h"
#include "pe_bytes.h"

#include <string.h>

static const char *const modules[] = {"kernel32.dll", "msvcrt.dll", "user32.dll", "oleaut32.dll", "advapi32.dll",
                                      "ole32.dll", "comctl32.dll", "shlwapi.dll", "shell32.dll", "gdi32.dll",
                                      "ntdll.dll"};
_Static_assert(sizeof modules / sizeof modules[0] == sizeof(((R86PlatformBridge *)0)->module_refs) / sizeof(uint32_t),
               "one reference counter per system module");
/* Opaque IDs cannot alias a 64-KiB-aligned PE base. */
#define MODULE_ID(i) (UINT32_C(0x71000001) + 2u * (uint32_t)(i))

typedef enum { HANDLE_A, HANDLE_W, LOAD_W, LOAD_EX_W, RELEASE, PROC, OEM, ACP, MB_TO_W, W_TO_MB,
               COMMAND_LINE_A, MODULE_NAME_A } LookupOp;
static const struct { const char *name; LookupOp op; unsigned args; } apis[] = {
    {"GetModuleHandleA", HANDLE_A, 1}, {"GetModuleHandleW", HANDLE_W, 1},
    {"LoadLibraryW", LOAD_W, 1}, {"LoadLibraryExW", LOAD_EX_W, 3},
    {"FreeLibrary", RELEASE, 1}, {"GetProcAddress", PROC, 2},
    {"GetACP", ACP, 0}, {"GetOEMCP", OEM, 0}, {"MultiByteToWideChar", MB_TO_W, 6}, {"WideCharToMultiByte", W_TO_MB, 8},
    {"GetCommandLineA", COMMAND_LINE_A, 0}, {"GetModuleFileNameA", MODULE_NAME_A, 3}
};

static int error(R86LookupCall *call, uint32_t code)
{
    call->bridge->last_error = code;
    *call->value = 0;
    return 1;
}

static int fault(R86LookupCall *call, uint32_t address)
{
    *call->value = address;
    return -1;
}

/* DLL names are ASCII. Long or non-ASCII strings simply have no export here. */
static int read_name(R86LookupCall *call, uint32_t va, unsigned width, char out[256])
{
    for (unsigned i = 0; i < 256; ++i) {
        uint32_t at = va + i * width;
        const uint8_t *p = r86_process_span(call->bridge->process, at, width, 0);
        if (!p) return fault(call, at);
        uint16_t c = width == 1 ? *p : pe_u16(p);
        if (c > 127) return 0;
        out[i] = (char)c;
        if (!c) return 1;
    }
    return 0;
}

static char *module_leaf(char *path)
{
    char *separator = strrchr(path, '\\');
    if (!separator) return path;
    *separator = '\0';
    return r86_same_dll(path, R86_SYSTEM_DIRECTORY) ? separator + 1 : NULL;
}

static int module(R86LookupCall *call, LookupOp op)
{
    if (!call->a[0]) {
        if (op == LOAD_W) return error(call, 87);
        *call->value = call->bridge->image->base;
        return 1;
    }
    char name[256];
    int valid = read_name(call, call->a[0], op == HANDLE_A ? 1 : 2, name);
    if (valid < 0) return -1;
    if (!valid) return error(call, 126);
    char *leaf = module_leaf(name);
    if (!leaf) return error(call, 126);
    size_t len = strlen(leaf);
    if (len && (size_t)(leaf - name) + len < sizeof name - 4 && !strchr(leaf, '.'))
        memcpy(leaf + len, ".dll", 5);
    for (unsigned i = 0; i < sizeof modules / sizeof modules[0]; ++i) {
        if (!r86_same_dll(leaf, modules[i])) continue;
        if (op == LOAD_W) {
            if (call->bridge->module_refs[i] == UINT32_MAX) return error(call, 8);
            ++call->bridge->module_refs[i];
        }
        *call->value = MODULE_ID(i);
        return 1;
    }
    return error(call, 126); /* ERROR_MOD_NOT_FOUND */
}

static int load_library_ex(R86LookupCall *call)
{
    enum { SEARCH_SYSTEM32 = 0x800, SEARCH_DEFAULT_DIRS = 0x1000 };
    uint32_t search = SEARCH_SYSTEM32 | SEARCH_DEFAULT_DIRS;
    if (call->a[1] || (call->a[2] & ~search)) return error(call, 87);
    /* For all three search modes the only providers are the virtual system DLLs. */
    return module(call, LOAD_W);
}

static int ansi_module_name(R86LookupCall *call)
{
    R86PlatformBridge *bridge = call->bridge;
    if (call->a[0] && call->a[0] != bridge->image->base) return error(call, 126);
    if (!call->a[2]) return error(call, 122);
    uint32_t source = r86_process_ansi_module_name(bridge->process);
    if (!source) return error(call, 8);
    R86PlatformCall request = {.bridge=bridge, .a={call->a[0], call->a[1], call->a[2]}};
    *call->value = r86_platform_copy_module_name(&request, source, 1);
    if (request.fault) return fault(call, request.fault_va);
    return 1;
}

static int supported(const char *dll, const char *name)
{
    if (r86_locale_supported(&(R86ProcessImport){dll, name})) return 1;
    if (r86_gui_supported(&(R86ProcessImport){dll, name})) return 1;
    if (r86_same_dll(dll, "shell32.dll")) return r86_folder_supported(name);
    if (r86_same_dll(dll, "shlwapi.dll")) return r86_shell_file_supported(name) || r86_shell_supported(name);
    if (r86_same_dll(dll, "kernel32.dll")) {
        for (size_t i = 0; i < sizeof apis / sizeof apis[0]; ++i)
            if (!strcmp(name, apis[i].name)) return 1;
        return r86_ini_supported(name) || r86_lstring_supported(name) || r86_local_supported(name) || r86_startup_supported(name) || r86_platform_supported(name) || r86_kernel_supported(name) ||
               r86_find_supported(name) || r86_event_supported(name) || r86_thread_supported(name) || r86_snapshot_supported(name) ||
               r86_mapping_supported(name) ||
               !strcmp(name, "SetConsoleCtrlHandler") || !strcmp(name, "VerSetConditionMask");
    }
    if (r86_same_dll(dll, "advapi32.dll")) return r86_token_supported(name) || r86_registry_supported(name);
    if (r86_same_dll(dll, "msvcrt.dll"))
        return r86_crt_supported(name) || !strcmp(name, "_iob") || !strcmp(name, "_adjust_fdiv") ||
               !strcmp(name, "sprintf");
    if (r86_same_dll(dll, "user32.dll"))
        return r86_monitor_supported(name) || r86_icons_supported(name) ||
               !strcmp(name, "GetIconInfo") || !strcmp(name, "CreateIconIndirect") ||
               r86_format_supported(name) || r86_user_supported(name);
    return 0;
}

static uint32_t oleaut(const char *name, uint32_t ordinal)
{
    static const struct { const char *name; unsigned ordinal; uint32_t target; } exports[] = {
        {"SysAllocString", 2, R86_API_SYS_ALLOC_STRING}, {"SysAllocStringLen", 4, R86_API_SYS_ALLOC_STRING_LEN},
        {"SysFreeString", 6, R86_API_SYS_FREE_STRING}, {"SysStringLen", 7, R86_API_SYS_STRING_LEN},
        {"VariantClear", 9, R86_API_VARIANT_CLEAR}, {"VariantCopy", 10, R86_API_VARIANT_COPY}
    };
    for (size_t i = 0; i < sizeof exports / sizeof exports[0]; ++i)
        if (name ? !strcmp(name, exports[i].name) : ordinal == exports[i].ordinal)
            return exports[i].target;
    return 0;
}

static int resolve(R86LookupCall *call, LookupOp op)
{
    unsigned i;
    for (i = 0; i < sizeof modules / sizeof modules[0]; ++i)
        if (call->a[0] == MODULE_ID(i)) break;
    if (i == sizeof modules / sizeof modules[0])
        return error(call, call->a[0] == call->bridge->image->base && op == PROC ? 127 : 6);
    if (op == RELEASE) {
        if (!call->bridge->module_refs[i]) return error(call, 6);
        --call->bridge->module_refs[i];
        *call->value = 1;
        return 1;
    }
    char name[256];
    uint32_t symbol = call->a[1], result = 0;
    if (symbol > UINT16_MAX) {
        int valid = read_name(call, symbol, 1, name);
        if (valid < 0) return -1;
        if (!valid) return error(call, 127);
        if (supported(modules[i], name))
            result = r86_process_import(modules[i], name, call->bridge->process->crt);
    }
    if (i == 3) result = oleaut(symbol > UINT16_MAX ? name : NULL, symbol);
    if (!result) return error(call, 127); /* ERROR_PROC_NOT_FOUND */
    if (call->bridge->image->cfg_slot)
        r86_import_target_add(&call->bridge->process->cfg_dynamic_imports, result);
    *call->value = result;
    return 1;
}

int r86_lookup_dispatch(R86PlatformBridge *bridge, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    for (size_t i = 0; i < sizeof apis / sizeof apis[0]; ++i) {
        if (strcmp(name, apis[i].name)) continue;
        R86LookupCall call = {.bridge = bridge, .value = value};
        unsigned n = apis[i].args;
        const uint8_t *args = r86_process_span(bridge->process, args_va, 4u * n, 0);
        if (*argc < n || (n && !args)) return fault(&call, args_va);
        for (unsigned j = 0; j < n; ++j) call.a[j] = pe_u32(args + 4*j);
        *argc = n;
        switch (apis[i].op) {
        case HANDLE_A: case HANDLE_W: case LOAD_W: return module(&call, apis[i].op);
        case LOAD_EX_W: return load_library_ex(&call);
        case RELEASE: case PROC: return resolve(&call, apis[i].op);
        case ACP: *value = r86_codepage_ansi(); return 1;
        case OEM: *value = r86_codepage_oem(); return 1;
        case COMMAND_LINE_A: *value = r86_process_ansi_command_line(bridge->process); return 1;
        case MODULE_NAME_A: return ansi_module_name(&call);
        case MB_TO_W: case W_TO_MB: return r86_codepage_convert(&call, apis[i].op == MB_TO_W);
        }
    }
    return 0;
}
