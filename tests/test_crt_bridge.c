#include "crt_bridge.h"
#include "pe_bytes.h"
#include "win86_adapter.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define BASE UINT32_C(0x400000)
enum { CODE = 0x100, TABLE = 0x200, IAT = 0x220, OUT = 0x240, ARGS = 0x300 };
static uint8_t ram[0x20000];
static R86CrtBridge bridge;
static uint32_t value;

static int call(const char *name, const uint32_t *args, unsigned n)
{
    for (unsigned i = 0; i < n; ++i)
        r86_put_u32(ram + ARGS + 4*i, args[i]);
    uint32_t argc = n;
    int handled = r86_crt_dispatch(&bridge, name, BASE + ARGS, &argc, &value);
    assert(argc == 0);
    return handled;
}

static int dispatch(void *context, uint32_t target, uint32_t sp, uint32_t *argc, uint32_t *result)
{
    const char *name = target == UINT32_C(0xfff01000) ? "_initterm" : "exit";
    return r86_crt_dispatch(context, name, sp, argc, result);
}

static size_t imm(uint8_t *dest, unsigned opcode, uint32_t operand)
{
    dest[0] = (uint8_t)opcode;
    r86_put_u32(dest + 1, operand);
    return 5;
}

static void constructors_and_exit(const R86PeImage *image)
{
    /* cdecl _initterm over two guest functions and one skipped null slot. */
    uint8_t *p = ram + CODE;
    p += imm(p, 0x68, BASE + TABLE + 12);
    p += imm(p, 0x68, BASE + TABLE);
    *p++ = 0xff; p += imm(p, 0x15, BASE + IAT);
    *p++ = 0x83; *p++ = 0xc4; *p++ = 8; /* caller reclaims both args */
    p += imm(p, 0xa1, BASE + OUT); *p = 0xc3;
    p = ram + CODE + 0x40;
    p += imm(p, 0xb8, 37); p += imm(p, 0xa3, BASE + OUT); *p = 0xc3;
    p = ram + CODE + 0x60;
    p += imm(p, 0xa1, BASE + OUT); p += imm(p, 0x05, 5);
    p += imm(p, 0xa3, BASE + OUT); *p = 0xc3;
    r86_put_u32(ram + TABLE, BASE + CODE + 0x40);
    r86_put_u32(ram + TABLE + 8, BASE + CODE + 0x60);
    r86_put_u32(ram + IAT, UINT32_C(0xfff01000));
    R86CodeRange code = {.rva = CODE, .size = 0x100};
    assert(EmuInitialize());
    assert(r86_win86_bind_section(BASE, ram, image->size, 0x18000, code));
    r86_win86_set_imports(dispatch, &bridge);
    assert(EmuExecute(BASE + CODE, 0) == 42);
    assert(r86_win86_last().result.status == R86_RETURNED);

    /* Registered in reverse order; exit must store 37 then add 5. */
    assert(call("_onexit", (uint32_t[]){BASE + CODE + 0x60}, 1) == 1);
    assert(call("_onexit", (uint32_t[]){BASE + CODE + 0x40}, 1) == 1);
    r86_put_u32(ram + OUT, 1000);
    p = ram + CODE + 0x80;
    p += imm(p, 0x68, 19); *p++ = 0xff; p += imm(p, 0x15, BASE + IAT + 4);
    *p = 0xcc; /* A returning exit would execute INT3. */
    r86_put_u32(ram + IAT + 4, UINT32_C(0xfff01001));
    assert(EmuExecute(BASE + CODE + 0x80, 0) == 19);
    assert(r86_win86_last().result.status == R86_PROCESS_EXIT && pe_u32(ram + OUT) == 42);
    assert(bridge.process->exit_code == 19 && bridge.process->exited);
    r86_win86_unbind();
}

static int run_lock_owner(void *context, uint32_t milliseconds)
{
    R86PlatformBridge *platform = context;
    assert(milliseconds == 1 && platform->thread_id == 102);
    platform->thread_id = 101;
    assert(call("_unlock", (uint32_t[]){8}, 1) == 1);
    platform->thread_id = 102;
    return 1;
}

static void lock_contention(void)
{
    uint32_t lock = 8;
    R86PlatformBridge platform = {.thread_id = 101, .thread_pause = run_lock_owner};
    platform.thread_context = &platform;
    bridge.platform = &platform;
    assert(call("_lock", &lock, 1) == 1);
    platform.thread_id = 102;
    assert(call("_unlock", &lock, 1) == 0 && bridge.locks[8].owner == 101);
    assert(call("_lock", &lock, 1) == 1 && bridge.locks[8].owner == 102);
    assert(call("_unlock", &lock, 1) == 1 && bridge.locks[8].depth == 0);
    bridge.platform = NULL;
}

static void cpp_startup(const R86Process *process)
{
    uint32_t crt = process->crt - BASE;
    uint32_t command = pe_u32(ram + crt + R86_CRT_ACMDLN);
    assert(command && ram[crt + R86_CRT_NULLSTR] == 0 && pe_u32(ram + crt + R86_CRT_NPOS) == UINT32_MAX);
    const char *line = (const char *)ram + (command - BASE);
    const char prefix[] = "\"/outside/7za.exe\" \"a\" \"";
    assert(!strncmp(line, prefix, sizeof prefix - 1));
#ifndef _WIN32
    assert(!strcmp(line, "\"/outside/7za.exe\" \"a\" \"??.7z\"")); /* CP1252 narrow, UTF-16 preserved separately. */
    assert(call("_ismbblead", (uint32_t[]){0x81}, 1) == 1 && !value);
#endif
    assert(call("??2@YAPAXI@Z", (uint32_t[]){0}, 1) == 1 && value);
    uint32_t alloc = value;
    assert(call("??3@YAXPAX@Z", &alloc, 1) == 1);
    uint32_t lock = 8;
    assert(call("_lock", &lock, 1) == 1 && call("_lock", &lock, 1) == 1);
    assert(call("_unlock", &lock, 1) == 1 && bridge.locks[8].depth == 1);
    assert(call("_unlock", &lock, 1) == 1 && bridge.locks[8].depth == 0);
    assert(call("_unlock", &lock, 1) == 0);
    lock_contention();
    uint32_t args[] = {BASE + CODE, BASE + OUT + 48, BASE + OUT + 52};
    assert(call("__dllonexit", args, 3) == 1 && value == args[0]);
    args[0] += 8;
    assert(call("__dllonexit", args, 3) == 1 && value == args[0]);
    uint32_t table = pe_u32(ram + OUT + 48);
    assert(pe_u32(ram + OUT + 52) == table + 8);
    assert(pe_u32(ram + table - BASE) == BASE + CODE && pe_u32(ram + table - BASE + 4) == args[0]);
}

static void editor_strings(void)
{
    enum { SRC = 0x510, DST = 0x560 };
    uint32_t src = BASE + SRC, dest = BASE + DST, end = BASE + sizeof ram;
    memcpy(ram + SRC, "font", 5);
    assert(call("strcpy", (uint32_t[]){dest,src}, 2) == 1 && value == dest);
    assert(!strcmp((const char *)ram + DST, "font"));
    memcpy(ram + SRC, "x", 2);
    memset(ram + DST, 42, 8);
    assert(call("strncpy", (uint32_t[]){dest,src,4}, 3) == 1 && value == dest);
    assert(!memcmp(ram + DST, "x\0\0\0*", 5));
    memcpy(ram + sizeof ram - 2, "YZ", 2); /* No NUL in the requested range. */
    assert(call("strncpy", (uint32_t[]){dest+1,end-2,2}, 3) == 1 && value == dest+1);
    assert(!memcmp(ram+DST, "xYZ\0*", 5));
    assert(call("strncat", (uint32_t[]){dest,end-2,1}, 3) == 1 && value == dest);
    assert(!strcmp((const char *)ram + DST, "xYZY"));
    assert(call("strncmp", (uint32_t[]){dest+1,end-2,2}, 3) == 1 && value == 0);
    assert(call("strncmp", (uint32_t[]){src,dest,8}, 3) == 1 && (int32_t)value < 0);
    assert(call("strchr", (uint32_t[]){dest,'Y'}, 2) == 1 && value == dest+1);
    assert(call("strchr", (uint32_t[]){dest,0}, 2) == 1 && value == dest+4);
    memcpy(ram+SRC, "ZY", 3);
    assert(call("strstr", (uint32_t[]){dest,src}, 2) == 1 && value == dest+2);
    assert(call("strstr", (uint32_t[]){src,dest}, 2) == 1 && value == 0);
    assert(call("strstr", (uint32_t[]){dest,src+2}, 2) == 1 && value == dest);
    assert(call("strcpy", (uint32_t[]){BASE+CODE,src}, 2) == -1 && value == BASE+CODE);
    assert(call("strncpy", (uint32_t[]){dest,end-2,3}, 3) == -1 && value == end);
    assert(call("strncpy", (uint32_t[]){dest,0,0}, 3) == 1 && value == dest);
    assert(call("strncat", (uint32_t[]){end-2,src,2}, 3) == -1 && value == end);
}

static void editor_ctype(void)
{
    const char *tests[] = {"isalnum", "isalpha", "isdigit", "isupper", "islower",
                           "ispunct", "isspace", "iscntrl"};
    enum { ALNUM=1, ALPHA=2, DIGIT=4, UPPER=8, LOWER=16, PUNCT=32, SPACE=64, CTRL=128 };
    static const struct { uint32_t input, matches, lower, upper; } cases[] = {
        {'A', ALNUM|ALPHA|UPPER, 'a', 'A'}, {'z', ALNUM|ALPHA|LOWER, 'z', 'Z'},
        {'9', ALNUM|DIGIT, '9', '9'}, {'_', PUNCT, '_', '_'}, {'~', PUNCT, '~', '~'},
        {' ', SPACE, ' ', ' '}, {'\t', SPACE|CTRL, '\t', '\t'}, {'\v', SPACE|CTRL, '\v', '\v'},
        {'\r', SPACE|CTRL, '\r', '\r'}, {0, CTRL, 0, 0}, {127, CTRL, 127, 127},
        {0x80, 0, 0x80, 0x80}, {0xff, 0, 0xff, 0xff}, {UINT32_MAX, 0, UINT32_MAX, UINT32_MAX},
        {UINT32_MAX-1, 0, UINT32_MAX-1, UINT32_MAX-1}, {0x141, 0, 0x141, 0x141}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        for (unsigned bit = 0; bit < sizeof tests / sizeof *tests; ++bit) {
            assert(call(tests[bit], &cases[i].input, 1) == 1);
            assert((value != 0) == !!(cases[i].matches & (1u << bit)));
        }
        assert(call("tolower", &cases[i].input, 1) == 1 && value == cases[i].lower);
        assert(call("toupper", &cases[i].input, 1) == 1 && value == cases[i].upper);
    }
}

int main(void)
{
    R86PeImage image = {.bytes = ram, .size = sizeof ram, .base = BASE, .image_size = 0x1000,
                        .process_rva = 0x2000, .process_size = 0x15000,
                        .code_rva = CODE, .code_size = 0x100};
    R86Process process;
    char *argv[] = {"/outside/7za.exe", "a", "한글.7z"};
    assert(r86_process_init(&process, &image, 3, argv));
    const char module[] = "R:\\7za.exe";
    const uint8_t *module_w = ram + (process.module_name_w - BASE);
    for (size_t i = 0; i < sizeof module; ++i)
        assert(pe_u16(module_w + 2*i) == (unsigned char)module[i]);
    assert(r86_crt_init(&bridge, &process));
    cpp_startup(&process);
    editor_strings();
    editor_ctype();
    assert(!pe_u32(ram + 0x2000 + R86_CRT_ADJUST_FDIV));
    assert(pe_u32(ram + 0x2000 + R86_CRT_IOB + 32 + 16) == 1);
    assert(call("__getmainargs", (uint32_t[]){BASE+OUT, BASE+OUT+4, BASE+OUT+8, 0, BASE+OUT+12}, 5) == 1);
    assert(pe_u32(ram + OUT) == 3 && pe_u32(ram + OUT + 4) == process.argv);
    assert(pe_u32(ram + OUT + 8) == process.envp);
    assert(!strcmp((char *)ram + (pe_u32(ram + (process.argv - BASE) + 8) - BASE), argv[2]));
    assert(call("__p___initenv", NULL, 0) == 1 && pe_u32(ram + (value - BASE)) == process.envp);
    assert(call("__getmainargs", (uint32_t[]){BASE+OUT, BASE+CODE, BASE+OUT+8, 0, BASE+OUT+12}, 5) == -1 && value == BASE+CODE);
    assert(call("malloc", (uint32_t[]){16}, 1) == 1 && value);
    uint32_t buf = value;
    assert(call("memset", (uint32_t[]){buf, 'w', 3}, 3) == 1 && value == buf);
    assert(call("memmove", (uint32_t[]){buf+1, buf, 3}, 3) == 1 && value == buf+1);
    assert(call("strlen", (uint32_t[]){buf}, 1) == 1 && value == 4);
    assert(call("memset", (uint32_t[]){BASE+CODE, 1, 1}, 3) == -1 && value == BASE+CODE);
    assert(call("free", &buf, 1) == 1);
    assert(call("free", &buf, 1) == -1 && value == buf);
    memcpy(ram + OUT + 32, "a\0b\0a\0b\0a\0c\0\0\0", 14);
    assert(call("wcsstr", (uint32_t[]){BASE+OUT+32,BASE+OUT+38}, 2) == 1 && value == BASE+OUT+38);
    constructors_and_exit(&image);
    r86_crt_close(&bridge);
    r86_process_close(&process);
    puts("PASS: i386 MSVCRT startup, guest memory, cdecl constructors and exit");
    return 0;
}
