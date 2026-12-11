#include "win86_adapter.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #e); exit(1); } } while (0)
enum {
    BASE = 0x10000, ENTRY = 0, OUTER = 32, INNER = 72, BAD_RET = 96,
    RECURSIVE = 112, WIDE = 144, X87_READ = 168, X87_ENTRY = 184,
    SLOT = 208, IMAGE = 240, CW_OUT = 244, CW_IN = 248, OUT_EDX = 252, NESTED_EDX = 256, RAM = 2048,
    TOP_IMPORT = 1, NESTED_IMPORT, RECURSE_IMPORT, WIDE_IMPORT
};
typedef struct {
    uint8_t ram[RAM];
    uint32_t cookie, proc;
    unsigned entered;
    int spawn_worker;
    R86Win86Outcome failure;
} Fixture;

static void put32(uint8_t *p, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(n >> (8 * i));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void call_import(uint8_t *p, uint32_t target)
{
    p[0] = 0xff;
    p[1] = 0x15;
    put32(p + 2, BASE + SLOT + target * 4);
}

static void prepare(Fixture *f)
{
    /* Entry makes ZF=1. Outer checks the message and depends on its ZF=1
     * surviving the nested call. Inner deliberately returns with ZF=0. */
    const uint8_t entry[] = {0xb9,0x34,0x12,0,0, 0x3d,0,0,0,0, 0,0,0,0,0,0, 0x75,7,
                             0x89,0x15,0,0,0,0, 0xc3, 0xcc};
    const uint8_t outer[] = {0xb9,0x78,0x56,0,0, 0x8b,0x44,0x24,8, 0x3d,1,4,0,0, 0x75,17,
                             0,0,0,0,0,0, 0x75,9, 0x89,0x15,0,0,0,0, 0xc2,16,0, 0xcc};
    const uint8_t inner[] = {0x8b,0x44,0x24,16, 0x3d,0,0,0,0, 0xc2,16,0};
    memcpy(f->ram + ENTRY, entry, sizeof entry);
    memcpy(f->ram + OUTER, outer, sizeof outer);
    memcpy(f->ram + INNER, inner, sizeof inner);
    call_import(f->ram + ENTRY + 10, TOP_IMPORT);
    call_import(f->ram + OUTER + 16, NESTED_IMPORT);
    put32(f->ram + ENTRY + 20, BASE + OUT_EDX);
    put32(f->ram + OUTER + 26, BASE + NESTED_EDX);
    f->ram[BAD_RET] = 0xc3;
    call_import(f->ram + RECURSIVE, RECURSE_IMPORT);
    memcpy(f->ram + RECURSIVE + 6, (uint8_t[]){0xc2,16,0}, 3);
    memset(f->ram + WIDE, 0x50, 12); /* PUSH EAX twelve times. */
    call_import(f->ram + WIDE + 12, WIDE_IMPORT);
    f->ram[WIDE + 18] = 0xc3;
    for (unsigned t = TOP_IMPORT; t <= WIDE_IMPORT; t++)
        put32(f->ram + SLOT + 4*t, t);
}

static void *worker(void *unused);

static int dispatch(void *context, uint32_t target, uint32_t args_va, uint32_t *argc, uint32_t *value)
{
    Fixture *f = context;
    ++f->entered;
    if (target != RECURSE_IMPORT) CHECK(r86_win86_callback_ready());
    if (target == WIDE_IMPORT) {
        CHECK(*argc == 12);
        *value = 12;
        return 1;
    }
    CHECK(*argc == 0);
    uint32_t ecx = r86_win86_import_ecx();
    if (target == TOP_IMPORT) CHECK(ecx == 0x1234);
    if (target == NESTED_IMPORT) CHECK(ecx == 0x5678);
    r86_win86_set_import_edx(target == NESTED_IMPORT ? 0x2222 : 0x1111);
    const uint32_t args[] = {f->cookie, 0x401, 0x89abcdef, f->cookie + 42};
    uint32_t proc = f->proc;
    if (target == NESTED_IMPORT) {
        CHECK(args_va >= BASE && args_va - BASE <= RAM - 20);
        const uint8_t *frame = f->ram + (args_va - BASE);
        CHECK(get32(frame) == UINT32_MAX);
        for (unsigned i = 0; i < 4; ++i)
            CHECK(get32(frame + 4u * (1 + i)) == args[i]);
        proc = INNER;
        if (f->spawn_worker) {
            pthread_t second;
            CHECK(!pthread_create(&second, NULL, worker, NULL));
            CHECK(!pthread_join(second, NULL));
        }
    }
    R86Win86Outcome previous = r86_win86_last();
    R86Win86Outcome callback = r86_win86_callback(BASE + proc, args);
    CHECK(r86_win86_import_ecx() == ecx);
    R86Win86Outcome last = r86_win86_last();
    CHECK(last.result.status == previous.result.status && last.cpu.eax == previous.cpu.eax);
    if (callback.result.status != R86_RETURNED) {
        if (!f->failure.result.status)
            f->failure = callback; /* Capture the innermost diagnostic. */
        *value = callback.result.instruction_address;
        return -1;
    }
    CHECK(callback.cpu.esp == args_va - 4 && callback.cpu.eip == UINT32_MAX);
    if (proc == INNER)
        CHECK(!(callback.cpu.eflags & 0x40));
    if (target == TOP_IMPORT && proc == OUTER) {
        CHECK(get32(f->ram + NESTED_EDX) == 0x2222);
        r86_win86_set_import_edx(0x3333);
    }
    *value = callback.cpu.eax;
    return 1;
}

static void bind_fixture(Fixture *f)
{
    prepare(f);
    CHECK(r86_win86_bind_section(BASE, f->ram, RAM, IMAGE, (R86CodeRange){0, SLOT}));
    r86_win86_set_imports(dispatch, f);
}

static void positive(Fixture *f)
{
    CHECK(EmuExecute(BASE + ENTRY, 0) == f->cookie + 42);
    R86Win86Outcome out = r86_win86_last();
    CHECK(out.result.status == R86_RETURNED && (out.cpu.eflags & 0x40));
    CHECK(get32(f->ram + OUT_EDX) == 0x3333);
    CHECK(out.cpu.esp == BASE + RAM && out.cpu.eip == UINT32_MAX);
}

static void check_callback_x87_control(void)
{
    Fixture f = {.proc = X87_READ};
    bind_fixture(&f);
    uint8_t save[] = {0xd9,0x3d,0,0,0,0, 0x0f,0xb7,0x05,0,0,0,0, 0xc2,16,0};
    put32(save + 2, BASE + CW_OUT);
    put32(save + 9, BASE + CW_OUT);
    memcpy(f.ram + X87_READ, save, sizeof save);
    uint8_t entry[] = {0xd9,0x2d,0,0,0,0, 0xb9,0x34,0x12,0,0, 0,0,0,0,0,0, 0xc3};
    put32(entry + 2, BASE + CW_IN);
    memcpy(f.ram + X87_ENTRY, entry, sizeof entry);
    call_import(f.ram + X87_ENTRY + 11, TOP_IMPORT);
    put32(f.ram + CW_IN, 0x077f);
    CHECK(EmuExecute(BASE + X87_ENTRY, 0) == 0x077f);
    CHECK(r86_win86_last().result.status == R86_RETURNED);

    /* Top-level calls on the same binding retain the x87 control word. */
    memcpy(f.ram + X87_ENTRY, save, sizeof save - 2);
    f.ram[X87_ENTRY + sizeof save - 3] = 0xc3;
    CHECK(EmuExecute(BASE + X87_ENTRY, 0) == 0x077f);
    CHECK(r86_win86_bind_section(BASE, f.ram, RAM, IMAGE, (R86CodeRange){0, SLOT}));
    CHECK(EmuExecute(BASE + X87_ENTRY, 0) == 0x037f);
    r86_win86_unbind();
}

static void *worker(void *unused)
{
    (void)unused;
    uint32_t args[4] = {0};
    CHECK(!r86_win86_callback_ready());
    CHECK(r86_win86_callback(BASE, args).result.status == R86_INVALID_ARGUMENT);
    Fixture f = {.cookie = 0x1234, .proc = OUTER};
    bind_fixture(&f);
    positive(&f);
    CHECK(f.entered == 2);
    r86_win86_unbind();
    return NULL;
}

int main(void)
{
    Fixture f = {.cookie = 5678, .proc = OUTER, .spawn_worker = 1};
    uint32_t args[4] = {0};
    CHECK(!r86_win86_callback_ready());
    CHECK(r86_win86_callback(BASE, args).result.status == R86_INVALID_ARGUMENT);
    bind_fixture(&f);
    CHECK(!r86_win86_callback_ready());
    CHECK(r86_win86_callback(BASE, args).result.status == R86_INVALID_ARGUMENT);
    positive(&f);
    CHECK(f.entered == 2);
    CHECK(EmuExecute(BASE + WIDE, 0) == 12);
    CHECK(r86_win86_last().cpu.esp == BASE + RAM);

    f.proc = BAD_RET;
    CHECK(!EmuExecute(BASE + ENTRY, 0));
    CHECK(f.failure.result.status == R86_STACK_IMBALANCE && f.failure.cpu.eax == 0);
    CHECK(f.failure.result.instruction_address == BASE + BAD_RET);
    CHECK(r86_win86_last().result.status == R86_MEMORY_FAULT);
    CHECK(r86_win86_last().result.access_address == BASE + BAD_RET);

    f.failure = (R86Win86Outcome){0};
    f.entered = 0;
    f.proc = RECURSIVE;
    CHECK(!EmuExecute(BASE + ENTRY, 0));
    CHECK(f.entered == 9 && f.failure.result.status == R86_CALLBACK_LIMIT);
    f.proc = OUTER;
    f.spawn_worker = 0;
    positive(&f); /* A failed nested call leaves the next dispatch usable. */
    r86_win86_unbind();
    check_callback_x87_control();
    puts("PASS: stdcall callbacks, nested stack/flags, two threads, fault propagation and reentry limit");
    return 0;
}
