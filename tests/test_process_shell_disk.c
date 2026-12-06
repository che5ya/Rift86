#include "process_shell_disk.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { BASE = 0x400000 };
static uint8_t mem[131072];
static R86PeImage image = {.bytes = mem, .base = BASE, .size = sizeof mem,
                           .process_rva = 4096, .process_size = 65536};
static R86Process process = {.image = &image, .crt = BASE + 4096};
static R86PlatformBridge platform = {.process = &process};
static R86LocalBridge local = {.platform = &platform};

static uint32_t call(const char *name, uint32_t va, int status)
{
    uint32_t argc = 1, value;
    r86_put_u32(mem, va);
    assert(r86_shell_file_supported(name));
    assert(r86_shell_file_dispatch(&local, name, BASE, &argc, &value) == status);
    assert(argc == 1);
    return value;
}

int main(void)
{
    const uint8_t text[] = {0x5c,0xd5,0x00,0xae,0,0};
    memcpy(mem + 95, text, sizeof text);
    uint32_t copy = call("StrDupW", BASE + 95, 1);
    assert(copy && copy != BASE + 95);
    assert(!memcmp(r86_process_span(&process, copy, sizeof text, 0), text, sizeof text));
    r86_put_u32(mem, copy);
    uint32_t argc = 1, value = 1;
    assert(r86_local_dispatch(&local, "LocalFree", BASE, &argc, &value) == 1 && !value);
    assert(!call("StrDupA", 0, 1));
    assert(call("StrDupW", UINT32_MAX, -1) == UINT32_MAX);
    memcpy(mem + 96, ".\0\0", 3);
    assert(call("PathFileExistsW", BASE + 96, 1) && call("PathIsDirectoryW", BASE + 96, 1));
    memcpy(mem + 96, "x\0:\0\\\0\0", 8);
    assert(!call("PathFileExistsW", BASE + 96, 1));
    assert(call("PathIsDirectoryW", UINT32_MAX, -1) == UINT32_MAX);
    r86_local_close(&local);
    r86_process_close(&process);
    puts("PASS: shell file attributes and owned ANSI/Unicode string copies");
}
