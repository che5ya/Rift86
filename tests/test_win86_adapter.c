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
    0x90, 0x8b                                          /* unsupported, truncated */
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
    CHECK(out.result.byte_count == 1 && out.result.bytes[0] == 0x90);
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

int main(void)
{
    uint8_t ram[RAM_SIZE] = {0};
    memcpy(ram, code, sizeof code);
    CHECK(EmuInitialize());
    CHECK(EmuExecute(image_base, 0) == 0 && r86_win86_last().result.status == R86_INVALID_ARGUMENT);
    check_bind_limits();
    CHECK(r86_win86_bind(image_base, ram, sizeof ram, IMAGE_SIZE));
    CHECK(EmuInitialize());
    check_call_and_frame(ram);
    check_arity(ram);
    check_diagnostics();
    check_thread_state();
    r86_win86_unbind();
    CHECK(EmuExecute(image_base, 0) == 0 && r86_win86_last().result.status == R86_INVALID_ARGUMENT);
    puts("PASS: Win86emu adapter exports, mapped calls, diagnostics and thread isolation");
    return EXIT_SUCCESS;
}
