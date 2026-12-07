#include "x86emul.h"
#include "win86_adapter.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s failed\n", __func__, __LINE__, #expr); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

enum {
    ADD = 0, NO_ARGS = 9, EIGHTH = 10, UNKNOWN = 15, SHORT_MOV = 16,
    IMAGE_SIZE = 17, RAM_SIZE = 128
};

static const uint8_t code[IMAGE_SIZE] = {
    0x8b, 0x44, 0x24, 0x04, 0x03, 0x44, 0x24, 0x08, 0xc3, /* add(a,b) */
    0xc3,                                               /* return */
    0x8b, 0x44, 0x24, 0x20, 0xc3,                       /* return arg 8 */
    0xcc, 0x8b                                          /* unsupported, truncated */
};

static const uint32_t image_base = 0x401003; /* Deliberately unaligned. */

static uint32_t load32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static void check_call_and_frame(uint8_t *ram)
{
    uint32_t top = (image_base + RAM_SIZE) & ~3u;
    CHECK(EmuExecute(image_base + ADD, 2, (DWORD)7, (DWORD)35) == 42);
    R86Win86Outcome out = r86_win86_last();
    CHECK(out.result.status == R86_RETURNED);
    CHECK(out.cpu.eax == 42 && out.cpu.esp == top);
    const uint8_t *frame = ram + (top - image_base) - 12;
    CHECK(load32(frame) == out.cpu.eip);
    CHECK(load32(frame + 4) == 7 && load32(frame + 8) == 35);
    CHECK(EmuExecute(image_base + ADD, 2, (DWORD)0xffffffff, (DWORD)1) == 0);
    out = r86_win86_last();
    CHECK(out.result.status == R86_RETURNED && (out.cpu.eflags & 0x41) == 0x41);
}

static void check_arity(uint8_t *ram)
{
    (void)EmuExecute(image_base + NO_ARGS, 0);
    CHECK(r86_win86_last().result.status == R86_RETURNED);
    CHECK(EmuExecute(image_base + EIGHTH, 8, (DWORD)1, (DWORD)2, (DWORD)3, (DWORD)4,
                     (DWORD)5, (DWORD)6, (DWORD)7, (DWORD)0xdeadbeef) == 0xdeadbeef);
    CHECK(r86_win86_last().result.status == R86_RETURNED);

    uint8_t before[RAM_SIZE];
    memcpy(before, ram, sizeof before);
    CHECK(EmuExecute(image_base, -1) == 0);
    CHECK(r86_win86_last().result.status == R86_INVALID_ARGUMENT);
    CHECK(EmuExecute(image_base, 9) == 0); /* Must reject before reading varargs. */
    CHECK(r86_win86_last().result.status == R86_INVALID_ARGUMENT);
    CHECK(memcmp(before, ram, sizeof before) == 0);
}

static void check_diagnostics(void)
{
    uint32_t invalid[] = {image_base - 1, image_base + IMAGE_SIZE, image_base + RAM_SIZE};
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        CHECK(EmuExecute(invalid[i], 0) == 0);
        R86Win86Outcome out = r86_win86_last();
        CHECK(out.result.status == R86_MEMORY_FAULT && out.result.access_address == invalid[i]);
    }
    CHECK(EmuExecute(image_base + UNKNOWN, 0) == 0);
    R86Win86Outcome out = r86_win86_last();
    CHECK(out.result.status == R86_UNSUPPORTED);
    CHECK(out.result.instruction_address == image_base + UNKNOWN);
    CHECK(out.result.byte_count == 1 && out.result.bytes[0] == 0xcc);
    CHECK(EmuExecute(image_base + SHORT_MOV, 0) == 0);
    out = r86_win86_last();
    CHECK(out.result.status == R86_TRUNCATED);
    CHECK(out.result.instruction_address == image_base + SHORT_MOV && out.cpu.eip == image_base + SHORT_MOV);
    CHECK(out.result.byte_count == 1 && out.result.bytes[0] == 0x8b);
}

static void *call_on_other_thread(void *unused)
{
    (void)unused;
    uint8_t ram[RAM_SIZE] = {0};
    memcpy(ram, code, sizeof code);
    CHECK(EmuExecute(image_base + ADD, 0) == 0);
    CHECK(r86_win86_last().result.status == R86_INVALID_ARGUMENT);
    const uint32_t base = 0x50000000;
    CHECK(r86_win86_bind(base, ram, sizeof ram, IMAGE_SIZE));
    CHECK(EmuExecute(base + ADD, 2, (DWORD)19, (DWORD)23) == 42);
    CHECK(r86_win86_last().cpu.esp == base + RAM_SIZE);
    r86_win86_unbind();
    return NULL;
}

static void check_thread_state(void)
{
    pthread_t thread;
    CHECK(EmuExecute(image_base + ADD, 2, (DWORD)1, (DWORD)2) == 3);
    CHECK(pthread_create(&thread, NULL, call_on_other_thread, NULL) == 0);
    CHECK(pthread_join(thread, NULL) == 0);
    CHECK(r86_win86_last().result.status == R86_RETURNED && r86_win86_last().cpu.eax == 3);
    CHECK(EmuExecute(image_base + ADD, 2, (DWORD)5, (DWORD)8) == 13);
}

static void check_bind_limits(void)
{
    uint8_t ram[64] = {0xc3};
    CHECK(!r86_win86_bind(0x1000, NULL, sizeof ram, 1));
    CHECK(!r86_win86_bind(0xfffffff0, ram, sizeof ram, 1));
    CHECK(!r86_win86_bind(0x1000, ram, sizeof ram, sizeof ram + 1));
    /* 28 image bytes and exactly 36 stack bytes at an aligned top. */
    CHECK(!r86_win86_bind(0x1000, ram, sizeof ram, 29));
    CHECK(r86_win86_bind(0x1000, ram, sizeof ram, 28));
    CHECK(!r86_win86_bind(0x2000, ram, sizeof ram, 29)); /* Keeps the valid binding. */
    (void)EmuExecute(0x1000, 8, (DWORD)0, (DWORD)0, (DWORD)0, (DWORD)0,
                     (DWORD)0, (DWORD)0, (DWORD)0, (DWORD)0);
    CHECK(r86_win86_last().result.status == R86_RETURNED);
    r86_win86_unbind();
}

static int reject_import(void *context, uint32_t token, uint32_t args_va,
                         uint32_t *argc, uint32_t *value)
{
    const uint8_t *ram = context;
    CHECK(token == 0x12345678 && *argc == 1);
    CHECK(args_va == 0x1038);
    CHECK(load32(ram + (args_va - 0x1000)) == 0); /* PUSH EAX */
    CHECK(load32(ram + (args_va - 0x1004)) == 0x1007); /* Saved PC */
    *value = 0x87654321;
    return -1;
}

static void check_import_faults(void)
{
    /* push eax; call [0x1010]; ret */
    uint8_t ram[64] = {0x50, 0xff, 0x15, 0x10, 0x10, 0, 0, 0xc3};
    ram[16] = 0x78; ram[17] = 0x56; ram[18] = 0x34; ram[19] = 0x12;
    CHECK(r86_win86_bind_section(0x1000, ram, sizeof ram, 24, (R86CodeRange){0, 8}));
    CHECK(EmuExecute(0x1000, 0) == 0);
    R86Win86Outcome out = r86_win86_last();
    CHECK(out.result.status == R86_IMPORT_FAULT && out.result.access_address == 0x12345678);
    CHECK(out.cpu.eip == 0x1001 && out.cpu.esp == 0x1038);

    ram[52] = 0x3a; /* A rejected CALL restores the word below ESP. */
    r86_win86_set_imports(reject_import, ram);
    CHECK(EmuExecute(0x1000, 0) == 0);
    out = r86_win86_last();
    CHECK(out.result.status == R86_MEMORY_FAULT && out.result.access_address == 0x87654321);
    CHECK(out.cpu.eip == 0x1001 && out.cpu.esp == 0x1038 && out.cpu.eflags == 2);
    CHECK(load32(ram + 52) == 0x3a);
    r86_win86_unbind();
}

typedef struct {
    const uint8_t *ram;
    int stop;
} StartupCall;

static int startup_import(void *context, uint32_t token, uint32_t args_va,
                          uint32_t *argc, uint32_t *value)
{
    StartupCall *call = context;
    CHECK(token == 0xfff00080 && *argc >= 1);
    CHECK(load32(call->ram + args_va - 0x1000) == 42);
    R86Win86Outcome inner = r86_win86_cdecl_callback(0x1030);
    CHECK(inner.result.status == R86_RETURNED && inner.cpu.eax == 1);
    *argc = 0;  /* cdecl caller pops its own arguments after the import thunk. */
    *value = inner.cpu.eax;
    if (call->stop) r86_win86_exit(77);
    return 1;
}

static void check_startup_thunk(void)
{
    uint8_t ram[160] = {
        0x64,0xa1,0,0,0,0, 0x50,                   /* Save previous FS:[0]. */
        0x64,0x89,0x25,0,0,0,0, 0x6a,42,
        0xe8,19,0,0,0, 0x59,0x03,0xc1,             /* CALL thunk; POP ECX; ADD EAX,ECX. */
        0x5a,0x64,0x89,0x15,0,0,0,0,0xc3,
        [40]=0xff,0x25,0x40,0x10,0,0,               /* Tail JMP via IAT. */
        [48]=0x64,0xa1,0,0,0,0,0x8b,0x00,0x83,0xc0,2,0xc3,
        [64]=0x80,0x00,0xf0,0xff
    };
    StartupCall call = {.ram=ram};
    CHECK(r86_win86_bind_section(0x1000, ram, sizeof ram, 80, (R86CodeRange){0,60}));
    r86_win86_set_imports(startup_import, &call);
    CHECK(EmuExecute(0x1000,0) == 43);
    CHECK(r86_win86_last().result.status == R86_RETURNED);
    call.stop = 1;
    CHECK(EmuExecute(0x1000,0) == 77);
    CHECK(r86_win86_last().result.status == R86_PROCESS_EXIT);
    r86_win86_unbind();
}

static void *read_other_tib(void *unused)
{
    (void)unused;
    uint8_t ram[96] = {0x64,0xa1,0,0,0,0,0xc3}; /* Read NT_TIB.ExceptionList. */
    CHECK(!r86_win86_set_tib(0x1010));
    CHECK(r86_win86_bind_section(0x2000, ram, sizeof ram, 48, (R86CodeRange){0,7}));
    CHECK(r86_win86_set_tib(0x2010));
    CHECK(EmuExecute(0x2000,0) == UINT32_MAX);
    r86_win86_unbind();
    return NULL;
}

static void check_guest_tib(void)
{
    const uint32_t base = 0x1000, tib = base + 48;
    uint8_t ram[160] = {
        0x64,0xa1,0x18,0,0,0, 0x8b,0x40,4, 0xc3, /* NT_TIB.Self->StackBase. */
        0xb8,0x78,0x56,0x34,0x12, 0x64,0xa3,0,0,0,0, 0xc3,
        0x64,0xa3,0x19,0,0,0, 0xc3              /* Crosses the end of NT_TIB. */
    };
    CHECK(r86_win86_bind_section(base, ram, sizeof ram, 112, (R86CodeRange){0,29}));
    CHECK(r86_win86_set_tib(tib));
    CHECK(load32(ram+48) == UINT32_MAX && load32(ram+52) == base+sizeof ram);
    CHECK(load32(ram+56) == base+112 && load32(ram+72) == tib);
    CHECK(!r86_win86_set_tib(base+4) && !r86_win86_set_tib(tib+1));
    CHECK(!r86_win86_set_tib(base+96) && !r86_win86_set_tib(UINT32_MAX-3));
    CHECK(EmuExecute(base,0) == base+sizeof ram);
    CHECK(EmuExecute(base+10,0) == 0x12345678 && load32(ram+48) == 0x12345678);
    pthread_t second;
    CHECK(!pthread_create(&second, NULL, read_other_tib, NULL));
    CHECK(!pthread_join(second, NULL));
    CHECK(load32(ram+48) == 0x12345678 && EmuExecute(base,0) == base+sizeof ram);
    uint8_t before[32];
    memcpy(before, ram+48, sizeof before);
    CHECK(EmuExecute(base+22,0) == 0);
    R86Result result = r86_win86_last().result;
    CHECK(result.status == R86_MEMORY_FAULT && result.access_address == tib+25);
    CHECK(memcmp(before, ram+48, sizeof before) == 0);
    r86_win86_unbind();
    CHECK(!r86_win86_set_tib(tib));
}

static void bind_guest_tls(uint8_t *ram, size_t size, uint8_t marker)
{
    const uint32_t base = 0x1000;
    const uint8_t code[] = {0x64,0xa1,0x2c,0,0,0, 0x8b,0x00, 0x8b,0x00, 0xc3,
                            0x64,0xa1,0x30,0,0,0, 0xc3};
    memcpy(ram, code, sizeof code);
    ram[97] = 0x10;
    ram[96] = 0x70; /* Vector points to the guest TLS block at 0x1070. */
    ram[112] = marker;
    CHECK(r86_win86_bind_section(base, ram, size, 128, (R86CodeRange){0, sizeof code}));
    CHECK(!r86_win86_set_teb_tls(base + 96, base + 96)); /* TEB crosses into the stack. */
    CHECK(!r86_win86_set_teb_tls(base + 32, base));
    CHECK(r86_win86_set_teb_tls(base + 32, base + 96));
    CHECK(EmuExecute(base, 0) == marker);
}

static void *read_other_tls(void *unused)
{
    (void)unused;
    uint8_t ram[192] = {0};
    bind_guest_tls(ram, sizeof ram, 19);
    r86_win86_unbind();
    return NULL;
}

static void check_guest_tls(void)
{
    uint8_t ram[192] = {0};
    bind_guest_tls(ram, sizeof ram, 42);
    pthread_t worker;
    CHECK(!pthread_create(&worker, NULL, read_other_tls, NULL));
    CHECK(!pthread_join(worker, NULL));
    CHECK(EmuExecute(0x1000, 0) == 42);
    CHECK(EmuExecute(0x100b, 0) == 0);
    CHECK(r86_win86_last().result.status == R86_MEMORY_FAULT);
    CHECK(r86_win86_set_tib(0x1020));
    CHECK(EmuExecute(0x1000, 0) == 0);
    CHECK(r86_win86_last().result.status == R86_MEMORY_FAULT);
    r86_win86_unbind();
}

int main(void)
{
    uint8_t ram[RAM_SIZE] = {0};
    memcpy(ram, code, sizeof code);
    CHECK(EmuInitialize());
    CHECK(EmuExecute(image_base, 0) == 0 && r86_win86_last().result.status == R86_INVALID_ARGUMENT);
    check_bind_limits();
    check_import_faults();
    check_startup_thunk();
    check_guest_tib();
    check_guest_tls();
    CHECK(r86_win86_bind(image_base, ram, sizeof ram, IMAGE_SIZE));
    CHECK(EmuInitialize());
    check_call_and_frame(ram);
    check_arity(ram);
    check_diagnostics();
    check_thread_state();
    r86_win86_unbind();
    CHECK(EmuExecute(image_base, 0) == 0 && r86_win86_last().result.status == R86_INVALID_ARGUMENT);
    puts("PASS: Win86emu adapter exports, mapped calls, diagnostics, cdecl thunk, guest NT_TIB and thread isolation");
    return EXIT_SUCCESS;
}
