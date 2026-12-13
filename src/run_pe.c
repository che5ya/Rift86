#include "runner_cli.h"
#include "runner_imports.h"
#include "oleaut_imports.h"
#include "process_resource.h"
#include "process_system.h"
#include "win86_adapter.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_FILE_BYTES = 64 * 1024 * 1024,
       DEFAULT_CONSOLE_STEPS = 20000000, DEFAULT_GUI_STEPS = 160000000 };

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
    case R86_X87_ERROR: return "pending guest x87 exception";
    case R86_MEMORY_FAULT: return "guest memory fault";
    case R86_STEP_LIMIT: return "instruction limit reached";
    case R86_CALLBACK_LIMIT: return "callback nesting limit reached";
    case R86_STACK_IMBALANCE: return "unbalanced stack";
    case R86_IMPORT_FAULT: return "unknown guest import target";
    case R86_CFG_FAULT: return "invalid CFG call target";
    case R86_INVALID_ARGUMENT: return "invalid call";
    default: return "unexpected engine status";
    }
}

static void trace_guest_code(const R86PeImage *image, uint32_t address)
{
    uint32_t start = image->base + image->code_rva;
    if (address < start || address - start >= image->code_size) return;
    size_t available = image->code_size - (address - start);
    const uint8_t *code = image->bytes + (address - image->base);
    fprintf(stderr, "Guest code at 0x%08" PRIx32 ":", address);
    for (size_t i = 0; i < available && i < 15; ++i)
        fprintf(stderr, " %02x", (unsigned)code[i]);
    fputc('\n', stderr);
}

static void report_failure(R86Result result, const RunnerImports *imports)
{
    const R86VariantBridge *variant = &imports->variant;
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
    if (result.status == R86_IMPORT_FAULT || result.status == R86_CFG_FAULT)
        fprintf(stderr, " (target 0x%08" PRIx32 ")", result.access_address);
    fputc('\n', stderr);
    if (imports->trace && result.status == R86_UNSUPPORTED)
        trace_guest_code(variant->image, result.instruction_address);
}

static int bind_initial_thread(R86Process *process)
{
    const R86PeImage *image = process->image;
    R86ThreadMemory memory = {0};
    if (!r86_thread_memory_prepare(process, &memory, 0) || !r86_thread_memory_bind(&memory)) return 0;
    if (image->tls.index_rva) r86_put_u32(image->bytes + image->tls.index_rva, 0);
    return 1;
}

static R86Result callback_status(const RunnerImports *imports, R86Result result)
{
    if (imports->threads.failure.status != R86_RETURNED) return imports->threads.failure;
    if (imports->console.callback_error.status != R86_RETURNED) return imports->console.callback_error;
    if (imports->crt.callback_error.status != R86_RETURNED) return imports->crt.callback_error;
    if (imports->window.callback_error.status != R86_RETURNED) return imports->window.callback_error;
    return result;
}

static int execute_image(const R86PeImage *image, RunnerImports *imports, int process)
{
    int trace = imports->trace;
    const R86PeTls *tls = &image->tls;
    if (trace && tls->index_rva)
        fprintf(stderr, "stage=tls status=begin callbacks=%u\n", tls->callback_count);
    for (unsigned i = 0; i < tls->callback_count; ++i) {
        uint32_t proc = tls->callbacks[i];
        if (trace) fprintf(stderr, "stage=tls-callback status=begin va=0x%08" PRIx32 "\n", proc);
        R86Win86Outcome call = r86_win86_tls_attach(proc, image->base);
        R86Result result = callback_status(imports, call.result);
        if (result.status == R86_PROCESS_EXIT) {
            if (trace) fprintf(stderr, "stage=tls status=exit guest_exit=%" PRIu32 "\n", call.cpu.eax);
            return (int)call.cpu.eax;
        }
        if (result.status == R86_RETURNED) continue;
        if (trace) fputs("stage=tls status=fail\n", stderr);
        report_failure(result, imports);
        return 1;
    }
    if (trace && tls->index_rva)
        fprintf(stderr, "stage=tls status=pass callbacks=%u\n", tls->callback_count);

    if (trace) fprintf(stderr, "stage=entry status=begin va=0x%08" PRIx32 "\n", image->entry);
    uint32_t value = EmuExecute(image->entry, 0);
    R86Result result = callback_status(imports, r86_win86_last().result);
    if (result.status == R86_RETURNED || result.status == R86_PROCESS_EXIT) {
        if (trace) fprintf(stderr, "stage=entry status=pass guest_exit=%" PRIu32 "\n", value);
        if (!process) printf("%" PRIu32 "\n", value);
        return process ? (int)value : 0;
    }
    if (trace) fputs("stage=entry status=fail\n", stderr);
    report_failure(result, imports);
    return 1;
}

static int guard_import(void *context, uint32_t target)
{
    const RunnerImports *imports = context;
    return r86_import_target_has(&imports->variant.image->cfg_imports, target) ||
           r86_import_target_has(&imports->process.cfg_dynamic_imports, target);
}

static int run_entry(const R86PeImage *image, int argc, char **argv, int trace, uint32_t step_limit)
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
    imports.monitor.platform = &imports.platform;
    imports.icons.platform = &imports.platform;
    imports.local.platform = &imports.platform;
    imports.clipboard = (R86Clipboard){.local=&imports.local, .window=&imports.window};
    imports.mapping.platform = &imports.platform;
    imports.gui.platform = &imports.platform;
    imports.tokens.platform = &imports.platform;
    imports.registry.platform = &imports.platform;
    imports.snapshots.platform = &imports.platform;
    imports.events.platform = &imports.platform;
    imports.events.threads = &imports.threads;
    imports.threads = (R86ThreadBridge){.platform=&imports.platform, .dispatch=r86_runner_dispatch,
        .guard=guard_import, .checkpoint=r86_runner_checkpoint, .context=&imports, .trace=trace,
        .step_limit=step_limit};
    r86_file_bridge_init(&imports.files, image->bytes, image->size, image->base);
    imports.files.code_rva = image->code_rva;
    imports.files.code_size = image->code_size;
    r86_window_bridge_init(&imports.window, image);
    imports.window.last_error = &imports.platform.last_error;
    imports.window.trace = trace;
    imports.gdi.window = &imports.window;
    imports.gdi.mapping = &imports.mapping;
    imports.window.gdi = &imports.gdi;
    imports.gdiplus = (R86GdiPlus){.platform = &imports.platform, .gdi = &imports.gdi};
    if (argc && (!r86_process_init(&imports.process, image, argc, argv) ||
                 !r86_crt_init(&imports.crt, &imports.process))) {
        fputs("Cannot initialize guest process arguments or CRT data\n", stderr);
        goto done;
    }
    if (argc) {
        imports.crt.platform = &imports.platform;
        imports.window.process = &imports.process;
        imports.window.icons = &imports.icons;
        if (!bind_initial_thread(&imports.process)) {
            fputs("Cannot initialize guest thread information block\n", stderr);
            goto done;
        }
        if (!r86_threads_init(&imports.threads)) {
            fputs("Cannot initialize the guest thread gate\n", stderr);
            goto done;
        }
        imports.gdiplus.initial_thread = imports.platform.thread_id;
        imports.window.active_workers = &imports.threads.running;
        imports.window.idle = r86_threads_pause;
        imports.window.idle_context = &imports.threads;
        r86_process_system_start(&imports.platform);
        r86_win86_set_step_limit(step_limit);
        r86_win86_set_checkpoint(r86_runner_checkpoint);
    }
    r86_win86_set_imports(r86_runner_dispatch, &imports);
    if (image->cfg_slot && !r86_win86_set_guard(image->cfg_slot, guard_import)) {
        fputs("Cannot initialize guest CFG check\n", stderr);
        goto done;
    }
    if (trace && image->cfg_slot)
        fprintf(stderr, "stage=cfg status=ready slot=0x%08" PRIx32 "\n", image->cfg_slot);
    rc = execute_image(image, &imports, argc != 0);
done:
    r86_threads_close(&imports.threads);
    r86_gdiplus_close(&imports.gdiplus);
    r86_clipboard_close(&imports.clipboard);
    r86_local_close(&imports.local);
    r86_resource_close(&imports.platform);
    r86_gui_close(&imports.gui);
    r86_token_close(&imports.tokens);
    r86_registry_close(&imports.registry);
    r86_event_close(&imports.events);
    r86_console_close(&imports.console);
    r86_find_close(&imports.find);
    r86_gdi_release_window_dcs(&imports.gdi);
    r86_window_bridge_close(&imports.window);
    r86_gdi_close(&imports.gdi);
    r86_mapping_close(&imports.mapping);
    r86_icons_close(&imports.icons);
    r86_monitor_close(&imports.monitor);
    r86_win86_unbind();
    r86_file_bridge_close(&imports.files);
    r86_bstr_bridge_close(&imports.bstr);
    r86_crt_close(&imports.crt);
    r86_process_close(&imports.process);
    return rc;
}

static uint32_t parse_step_limit(const char *text)
{
    if (*text < '0' || *text > '9') return 0;
    char *end = NULL;
    uintmax_t value = strtoumax(text, &end, 10);
    return !*end && value <= UINT32_MAX ? (uint32_t)value : 0;
}

static int usage(void)
{
    fputs("Usage: rift86-run [--trace] [--process [--max-steps N]] FILE.exe [GUEST-ARGS...]\n", stderr);
    return 1;
}

int r86_run_cli(int argc, char **argv)
{
    int trace = 0, process = 0, i = 1;
    uint32_t step_limit = 0;
    for (; i < argc; ++i) {
        if (!strcmp(argv[i], "--trace")) trace = 1;
        else if (!strcmp(argv[i], "--process")) process = 1;
        else if (!strcmp(argv[i], "--max-steps")) {
            if (++i >= argc || !(step_limit = parse_step_limit(argv[i]))) return usage();
        }
        else break;
    }
    if (i >= argc || (!process && (argc - i != 1 || step_limit))) return usage();
    if (trace) fputs("stage=load status=begin\n", stderr);
    R86PeImage image;
    if (!load_file(argv[i], &image, process)) {
        if (trace) fputs("stage=load status=fail\n", stderr);
        return 1;
    }
    if (trace) fprintf(stderr, "stage=load status=pass imports=%u\n", image.import_count);
    if (!step_limit)
        step_limit = image.subsystem == R86_PE_SUBSYSTEM_GUI ? DEFAULT_GUI_STEPS : DEFAULT_CONSOLE_STEPS;
    if (trace && process) fprintf(stderr, "stage=process step_limit=%" PRIu32 "\n", step_limit);
    int status = run_entry(&image, process ? argc - i : 0, argv + i, trace, step_limit);
    free(image.bytes);
    return status;
}
