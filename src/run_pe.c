#include "bstr_bridge.h"
#include "file_bridge.h"
#include "crt_bridge.h"
#include "platform_bridge.h"
#include "process_user.h"
#include "process_lookup.h"
#include "process_find.h"
#include "process_gui.h"
#include "process_format.h"
#include "process_lstring.h"
#include "process_locale.h"
#include "process_shell.h"
#include "process_shell_disk.h"
#include "process_local.h"
#include "process_resource.h"
#include "process_startup.h"
#include "process_kernel.h"
#include "process_console.h"
#include "process_system.h"
#include "process_token.h"
#include "runner_cli.h"
#include "oleaut_imports.h"
#include "pe32.h"
#include "variant_bridge.h"
#include "win86_adapter.h"
#include "window_bridge.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_FILE_BYTES = 64 * 1024 * 1024 };

/* Keep host file access outside the PE parser and the guest interpreter. */
static int load_file(const char *path, R86PeImage *image, int process)
{
    FILE *stream = r86_open_input(path);
    if (!stream) {
        perror(path);
        return 0;
    }
    long length = fseek(stream, 0, SEEK_END) == 0 ? ftell(stream) : -1;
    if (length < 0 || length > MAX_FILE_BYTES || fseek(stream, 0, SEEK_SET) != 0) {
        fprintf(stderr, "Cannot size input or file exceeds 64 MiB: %s\n", path);
        fclose(stream);
        return 0;
    }
    size_t size = (size_t)length;
    uint8_t *file = malloc(size ? size : 1);
    if (!file || fread(file, 1, size, stream) != size) {
        fprintf(stderr, "Cannot read input into memory: %s\n", path);
        free(file);
        fclose(stream);
        return 0;
    }
    fclose(stream);
    R86PeImportError error;
    R86PeStatus status = process ? r86_pe_load_process(file, size, image, &error)
                                 : r86_pe_load_ex(file, size, image, &error);
    free(file);
    if (status == R86_PE_UNRESOLVED)
        fprintf(stderr, "PE32 load: %s: %s!%s\n", r86_pe_message(status),
                error.dll, error.symbol);
    else if (status == R86_PE_DIRECTORY)
        fprintf(stderr, "PE32 load: %s #%" PRIu32 "\n", r86_pe_message(status),
                error.directory_index);
    else if (status != R86_PE_OK)
        fprintf(stderr, "PE32 load: %s\n", r86_pe_message(status));
    return status == R86_PE_OK;
}

static const char *execution_error(R86Status status)
{
    switch (status) {
    case R86_UNSUPPORTED: return "unsupported instruction";
    case R86_TRUNCATED: return "truncated instruction";
    case R86_DIVIDE_ERROR: return "guest integer divide error";
    case R86_MEMORY_FAULT: return "guest memory fault";
    case R86_STEP_LIMIT: return "instruction limit reached";
    case R86_CALLBACK_LIMIT: return "callback nesting limit reached";
    case R86_STACK_IMBALANCE: return "unbalanced stack";
    case R86_IMPORT_FAULT: return "unknown guest import target";
    case R86_INVALID_ARGUMENT: return "invalid call";
    default: return "unexpected engine status";
    }
}

typedef struct {
    R86BstrBridge bstr;
    R86FileBridge files;
    R86WindowBridge window;
    R86VariantBridge variant;
    R86Process process;
    R86CrtBridge crt;
    R86PlatformBridge platform;
    R86TokenBridge tokens;
    R86GuiBridge gui;
    R86LocalBridge local;
    R86Console console;
    R86FindBridge find;
    unsigned char called[512]; /* One bit per reserved process import slot. */
    int trace;
} RunnerImports;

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
    if (r86_same_dll(symbol->dll, "SHLWAPI.dll")) {
        int file = r86_shell_file_dispatch(&imports->local, symbol->name, args_va, argc, value);
        if (file) return file;
        return r86_shell_dispatch(&imports->process, symbol->name, args_va, argc, value);
    }
    if (r86_same_dll(symbol->dll, "MSVCRT.dll"))
        return r86_crt_dispatch(&imports->crt, symbol->name, args_va, argc, value);
    if (r86_same_dll(symbol->dll, "USER32.dll")) {
        int formatted = r86_format_dispatch(&imports->process, symbol->name, args_va, argc, value);
        if (formatted) return formatted;
        return r86_user_dispatch(&imports->process, symbol->name, args_va, argc, value);
    }
    if (r86_same_dll(symbol->dll, "ADVAPI32.dll"))
        return r86_token_dispatch(&imports->tokens, symbol->name, args_va, argc, value);
    if (!r86_same_dll(symbol->dll, "KERNEL32.dll")) return 0;
    if (!strcmp(symbol->name, "CloseHandle")) {
        int token = r86_token_dispatch(&imports->tokens, symbol->name, args_va, argc, value);
        if (token) return token;
    }
    int handled = r86_lstring_dispatch(&imports->process, symbol->name, args_va, argc, value);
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

static int dispatch(void *context, uint32_t target, uint32_t args_va,
                    uint32_t *argc, uint32_t *value)
{
    RunnerImports *imports = context;
    if (!r86_console_poll(&imports->console)) return -1;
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
    return r86_window_dispatch(&imports->window, target, args_va, argc, value);
}

static void report_failure(R86Result result, const R86VariantBridge *variant)
{
    const R86ProcessImport *symbol = r86_process_symbol(result.access_address);
    if (result.status == R86_IMPORT_FAULT && symbol)
        fprintf(stderr, "Guest execution: unsupported call %s!%s", symbol->dll, symbol->name);
    else if (result.status == R86_IMPORT_FAULT &&
             (result.access_address == R86_API_VARIANT_COPY || result.access_address == R86_API_VARIANT_CLEAR) &&
             variant->unsupported_operand)
        fprintf(stderr, "Guest execution: unsupported OLEAUT32.dll!%s %s VARTYPE 0x%04x",
                variant->unsupported_api, variant->unsupported_operand, (unsigned)variant->unsupported_type);
    else
        fprintf(stderr, "Guest execution: %s", execution_error(result.status));
    fprintf(stderr, " at 0x%08" PRIx32, result.instruction_address);
    for (unsigned i = 0; i < result.byte_count; i++)
        fprintf(stderr, " %02x", (unsigned)result.bytes[i]);
    if (result.status == R86_MEMORY_FAULT)
        fprintf(stderr, " (access 0x%08" PRIx32 ")", result.access_address);
    if (result.status == R86_IMPORT_FAULT)
        fprintf(stderr, " (target 0x%08" PRIx32 ")", result.access_address);
    fputc('\n', stderr);
}

static int run_entry(const R86PeImage *image, int argc, char **argv, int trace)
{
    R86CodeRange code = {.rva = image->code_rva, .size = image->code_size};
    size_t stack_rva = image->image_size + image->heap_size + image->process_size;
    if (!EmuInitialize() ||
        !r86_win86_bind_section(image->base, image->bytes, image->size, stack_rva, code)) {
        fputs("Cannot bind PE32 guest image, heap and stack\n", stderr);
        return 1;
    }
    int rc = 1;
    RunnerImports imports = {.bstr = {.image = image}, .variant = {.image = image}, .trace = trace};
    imports.variant.bstr = &imports.bstr;
    imports.platform = (R86PlatformBridge){.image=image, .process=&imports.process, .files=&imports.files};
    imports.find.platform = &imports.platform;
    imports.local.platform = &imports.platform;
    imports.gui.platform = &imports.platform;
    imports.tokens.platform = &imports.platform;
    r86_file_bridge_init(&imports.files, image->bytes, image->size, image->base);
    imports.files.code_rva = image->code_rva;
    imports.files.code_size = image->code_size;
    r86_window_bridge_init(&imports.window, image);
    if (argc && (!r86_process_init(&imports.process, image, argc, argv) ||
                 !r86_crt_init(&imports.crt, &imports.process))) {
        fputs("Cannot initialize guest process arguments or CRT data\n", stderr);
        goto done;
    }
    if (argc) {
        uint32_t tib = r86_process_alloc(&imports.process, R86_NT_TIB_SIZE);
        if (!tib || !r86_win86_set_tib(tib)) {
            fputs("Cannot initialize guest thread information block\n", stderr);
            goto done;
        }
        r86_process_system_start(&imports.platform);
        r86_win86_set_step_limit(20000000);
    }
    r86_win86_set_imports(dispatch, &imports);
    if (trace) fprintf(stderr, "stage=entry status=begin va=0x%08" PRIx32 "\n", image->entry);
    uint32_t value = EmuExecute(image->entry, 0);
    R86Result result = r86_win86_last().result;
    if (imports.window.callback_error.status != R86_RETURNED)
        result = imports.window.callback_error;
    if (imports.crt.callback_error.status != R86_RETURNED)
        result = imports.crt.callback_error;
    if (imports.console.callback_error.status != R86_RETURNED)
        result = imports.console.callback_error;
    if (result.status == R86_RETURNED || result.status == R86_PROCESS_EXIT) {
        if (trace) fprintf(stderr, "stage=entry status=pass guest_exit=%" PRIu32 "\n", value);
        if (!argc) printf("%" PRIu32 "\n", value);
        rc = argc ? (int)value : 0;
    } else {
        if (trace) fputs("stage=entry status=fail\n", stderr);
        report_failure(result, &imports.variant);
    }
done:
    r86_local_close(&imports.local);
    r86_resource_close(&imports.platform);
    r86_gui_close(&imports.gui);
    r86_token_close(&imports.tokens);
    r86_console_close(&imports.console);
    r86_find_close(&imports.find);
    r86_window_bridge_close(&imports.window);
    r86_win86_unbind();
    r86_file_bridge_close(&imports.files);
    r86_bstr_bridge_close(&imports.bstr);
    r86_crt_close(&imports.crt);
    r86_process_close(&imports.process);
    return rc;
}

int r86_run_cli(int argc, char **argv)
{
    int trace = 0, process = 0, i = 1;
    for (; i < argc; ++i) {
        if (!strcmp(argv[i], "--trace")) trace = 1;
        else if (!strcmp(argv[i], "--process")) process = 1;
        else break;
    }
    if (i >= argc || (!process && argc - i != 1)) {
        fputs("Usage: rift86-run [--trace] [--process] FILE.exe [GUEST-ARGS...]\n", stderr);
        return 1;
    }
    if (trace) fputs("stage=load status=begin\n", stderr);
    R86PeImage image;
    if (!load_file(argv[i], &image, process)) {
        if (trace) fputs("stage=load status=fail\n", stderr);
        return 1;
    }
    if (trace) fprintf(stderr, "stage=load status=pass imports=%u\n", image.import_count);
    int status = run_entry(&image, process ? argc - i : 0, argv + i, trace);
    free(image.bytes);
    return status;
}
