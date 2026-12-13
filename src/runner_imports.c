#include "runner_imports.h"
#include "oleaut_imports.h"
#include "process_folder.h"
#include "process_format.h"
#include "process_ini.h"
#include "process_kernel.h"
#include "process_locale.h"
#include "process_lookup.h"
#include "process_lstring.h"
#include "process_resource.h"
#include "process_shell.h"
#include "process_shell_disk.h"
#include "process_startup.h"
#include "process_user.h"
#include "process_text_unicode.h"
#include "pe_bytes.h"
#include "win86_adapter.h"
#include "window_imports.h"

#include <stdio.h>
#include <string.h>

static int version_mask(R86Process *process, uint32_t va, uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = *argc >= 4 ? r86_process_span(process, va, 16, 0) : NULL;
    if (!args) { *value = va; return -1; }
    uint64_t mask = (uint64_t)pe_u32(args + 4) << 32 | pe_u32(args);
    mask = r86_platform_version_mask(mask, pe_u32(args + 8), args[12]);
    *argc = 4;
    *value = (uint32_t)mask;
    r86_win86_set_import_edx((uint32_t)(mask >> 32));
    return 1;
}

static int process_import(RunnerImports *imports, const R86ProcessImport *symbol, uint32_t args_va,
                          uint32_t *argc, uint32_t *value)
{
    if (r86_same_dll(symbol->dll, "KERNEL32.dll") ||
        (r86_same_dll(symbol->dll, "USER32.dll") && !strcmp(symbol->name, "LoadStringW"))) {
        int resource = r86_resource_dispatch(&imports->platform, symbol->name, args_va, argc, value);
        if (resource) return resource;
    }
    int locale = r86_locale_dispatch(&imports->platform, symbol, args_va, argc, value);
    if (locale) return locale;
    int gui = r86_gui_dispatch(&imports->gui, symbol, args_va, argc, value);
    if (gui) return gui;
    int drawing = r86_gdi_dispatch(&imports->gdi, symbol, args_va, argc, value);
    if (drawing) return drawing;
    drawing = r86_gdiplus_dispatch(&imports->gdiplus, symbol, args_va, argc, value);
    if (drawing) return drawing;
    if (r86_same_dll(symbol->dll, "COMCTL32.dll") && !strcmp(symbol->name, "CreateStatusWindowW"))
        return r86_window_named_dispatch(&imports->window, symbol->name, args_va, argc, value);
    if (r86_same_dll(symbol->dll, "COMDLG32.dll"))
        return r86_window_file_dialog(&imports->window, symbol->name, args_va, argc, value);
    if (r86_same_dll(symbol->dll, "SHELL32.dll")) {
        if (!strcmp(symbol->name, "DragAcceptFiles"))
            return r86_window_named_dispatch(&imports->window, symbol->name, args_va, argc, value);
        return r86_folder_dispatch(&imports->platform, symbol->name, args_va, argc, value);
    }
    if (r86_same_dll(symbol->dll, "SHLWAPI.dll")) {
        int file = r86_shell_file_dispatch(&imports->local, symbol->name, args_va, argc, value);
        if (file) return file;
        return r86_shell_dispatch(&imports->process, symbol->name, args_va, argc, value);
    }
    if (r86_same_dll(symbol->dll, "MSVCRT.dll")) {
        if (!strcmp(symbol->name, "sprintf"))
            return r86_format_dispatch(&imports->process, symbol->name, args_va, argc, value);
        return r86_crt_dispatch(&imports->crt, symbol->name, args_va, argc, value);
    }
    if (r86_same_dll(symbol->dll, "MSVCP60.dll"))
        return r86_msvcp60_dispatch(&imports->crt, symbol->name, args_va, argc, value);
    if (r86_same_dll(symbol->dll, "USER32.dll")) {
        int modal = r86_window_modal(&imports->window, symbol->name, args_va, argc, value);
        if (modal) return modal;
        int clipboard = r86_clipboard_dispatch(&imports->clipboard, symbol->name, args_va, argc, value);
        if (clipboard) return clipboard;
        int monitor = r86_monitor_dispatch(&imports->monitor, symbol->name, args_va, argc, value);
        if (monitor) return monitor;
        int icons = r86_icons_dispatch(&imports->icons, symbol->name, args_va, argc, value);
        if (icons) return icons;
        int window = r86_window_named_dispatch(&imports->window, symbol->name, args_va, argc, value);
        if (window) return window;
        int formatted = r86_format_dispatch(&imports->process, symbol->name, args_va, argc, value);
        if (formatted) return formatted;
        return r86_user_dispatch(&imports->process, symbol->name, args_va, argc, value);
    }
    if (r86_same_dll(symbol->dll, "ADVAPI32.dll")) {
        if (!strcmp(symbol->name, "IsTextUnicode"))
            return r86_text_unicode(&imports->process, args_va, argc, value);
        int registry = r86_registry_dispatch(&imports->registry, symbol->name, args_va, argc, value);
        if (registry) return registry;
        return r86_token_dispatch(&imports->tokens, symbol->name, args_va, argc, value);
    }
    if (!r86_same_dll(symbol->dll, "KERNEL32.dll")) return 0;
    if (!strcmp(symbol->name, "VerSetConditionMask"))
        return version_mask(&imports->process, args_va, argc, value);
    int handled = r86_thread_dispatch(&imports->threads, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_mapping_dispatch(&imports->mapping, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_event_dispatch(&imports->events, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_snapshot_dispatch(&imports->snapshots, symbol->name, args_va, argc, value);
    if (handled) return handled;
    if (!strcmp(symbol->name, "CloseHandle")) {
        int token = r86_token_dispatch(&imports->tokens, symbol->name, args_va, argc, value);
        if (token) return token;
    }
    handled = r86_ini_dispatch(&imports->platform, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_lstring_dispatch(&imports->process, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_local_dispatch(&imports->local, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_startup_dispatch(&imports->platform, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_lookup_dispatch(&imports->platform, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_kernel_dispatch(&imports->platform, symbol->name, args_va, argc, value);
    if (handled) return handled;
    handled = r86_find_dispatch(&imports->find, symbol->name, args_va, argc, value);
    if (handled) return handled;
    if (!strcmp(symbol->name, "SetConsoleCtrlHandler"))
        return r86_console_control(&imports->console, &imports->platform, args_va, argc, value);
    return r86_platform_dispatch(&imports->platform, symbol->name, args_va, argc, value);
}

int r86_runner_dispatch(void *context, uint32_t target, uint32_t args_va,
                    uint32_t *argc, uint32_t *value)
{
    RunnerImports *imports = context;
    if (!r86_threads_continue(&imports->threads)) return 1;
    if (imports->threads.current == &imports->threads.initial && !r86_console_poll(&imports->console)) return -1;
    const R86ProcessImport *symbol = r86_process_symbol(target);
    if (symbol && imports->process.image) {
        unsigned index = target - R86_PROCESS_IMPORT_BASE;
        unsigned mask = 1u << (index % 8);
        if (imports->trace && !(imports->called[index / 8] & mask)) {
            imports->called[index / 8] |= (unsigned char)mask;
            fprintf(stderr, "stage=import call=%s!%s\n", symbol->dll, symbol->name);
        }
        return process_import(imports, symbol, args_va, argc, value);
    }
    if (target == R86_API_SYS_STRING_LEN)
        return r86_sys_string_len(&imports->bstr, args_va, argc, value);
    if (target == R86_API_VARIANT_CLEAR)
        return r86_variant_clear(&imports->variant, args_va, argc, value);
    if (target == R86_API_SYS_ALLOC_STRING)
        return r86_sys_alloc_string(&imports->bstr, args_va, argc, value);
    if (target == R86_API_SYS_ALLOC_STRING_LEN)
        return r86_sys_alloc_string_len(&imports->bstr, args_va, argc, value);
    if (target == R86_API_SYS_FREE_STRING)
        return r86_sys_free_string(&imports->bstr, args_va, argc, value);
    if (target == R86_API_VARIANT_COPY)
        return r86_variant_copy(&imports->variant, args_va, argc, value);
    int handled = r86_file_dispatch(&imports->files, target, args_va, argc, value);
    if (handled)
        return handled;
    /* The loader gives SendMessageW a fixed token before consulting the named import catalog. */
    if (target == R86_API_SEND_MESSAGE_W && imports->process.image) {
        handled = r86_window_modal(&imports->window, "SendMessageW", args_va, argc, value);
        if (handled) return handled;
    }
    return r86_window_dispatch(&imports->window, target, args_va, argc, value);
}

void r86_runner_checkpoint(void *context)
{
    RunnerImports *imports = context;
    if (imports->threads.running && r86_threads_continue(&imports->threads))
        r86_threads_pause(&imports->threads, 0);
}
