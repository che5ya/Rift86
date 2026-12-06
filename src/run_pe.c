#include "bstr_bridge.h"
#include "file_bridge.h"
#include "oleaut_imports.h"
#include "pe32.h"
#include "variant_bridge.h"
#include "win86_adapter.h"
#include "window_bridge.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

enum { MAX_FILE_BYTES = 64 * 1024 * 1024 };

/* Keep host file access outside the PE parser and the guest interpreter. */
static int load_file(const char *path, R86PeImage *image)
{
    FILE *stream = fopen(path, "rb");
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
    R86PeStatus status = r86_pe_load_ex(file, size, image, &error);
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
} RunnerImports;

static int dispatch(void *context, uint32_t target, uint32_t args_va,
                    uint32_t *argc, uint32_t *value)
{
    RunnerImports *imports = context;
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

static int report_result(R86Result result, uint32_t value, const R86VariantBridge *variant)
{
    if (result.status == R86_RETURNED) {
        printf("%" PRIu32 "\n", value);
        return EXIT_SUCCESS;
    }
    if (result.status == R86_IMPORT_FAULT && result.access_address == R86_API_VARIANT_COPY &&
        variant->unsupported_operand)
        fprintf(stderr, "Guest execution: unsupported OLEAUT32.dll!VariantCopy %s VARTYPE 0x%04x",
                variant->unsupported_operand, (unsigned)variant->unsupported_type);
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
    return EXIT_FAILURE;
}

static int run_entry(const R86PeImage *image)
{
    R86CodeRange code = {.rva = image->code_rva, .size = image->code_size};
    size_t stack_rva = image->image_size + image->heap_size;
    if (!EmuInitialize() ||
        !r86_win86_bind_section(image->base, image->bytes, image->size, stack_rva, code)) {
        fputs("Cannot bind PE32 guest image, heap and stack\n", stderr);
        return EXIT_FAILURE;
    }
    RunnerImports imports = {.bstr = {.image = image}, .variant = {.image = image}};
    r86_file_bridge_init(&imports.files, image->bytes, image->size, image->base);
    imports.files.code_rva = image->code_rva;
    imports.files.code_size = image->code_size;
    r86_window_bridge_init(&imports.window, image);
    r86_win86_set_imports(dispatch, &imports);
    uint32_t value = EmuExecute(image->entry, 0);
    R86Result result = r86_win86_last().result;
    if (imports.window.callback_error.status != R86_RETURNED)
        result = imports.window.callback_error;
    r86_window_bridge_close(&imports.window);
    r86_win86_unbind();
    r86_file_bridge_close(&imports.files);
    r86_bstr_bridge_close(&imports.bstr);
    return report_result(result, value, &imports.variant);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fputs("Usage: rift86-run FILE.exe\n", stderr);
        return EXIT_FAILURE;
    }
    R86PeImage image;
    if (!load_file(argv[1], &image))
        return EXIT_FAILURE;
    int status = run_entry(&image);
    free(image.bytes);
    return status;
}
