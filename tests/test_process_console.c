#include "process_console.h"
#include "pe_bytes.h"
#include "win86_adapter.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Console test line %d\n", __LINE__); exit(1); } } while (0)
enum { BASE = 0x10000, CALLBACK = 32, SLOT = 96,ARGS = 128, SEEN = 148 };
static R86Console console;
static unsigned char bytes[512];
static R86PeImage image = {.base=BASE, .bytes=bytes, .size=sizeof bytes, .code_size=64};
static R86Process process = {.image=&image};
static R86PlatformBridge platform = {.process=&process, .image=&image};

static void configure(uint32_t handler, uint32_t add, uint32_t expected)
{
    uint32_t argc = 2, value = 0;
    r86_put_u32(bytes + ARGS, handler);
    r86_put_u32(bytes + ARGS + 4, add);
    CHECK(r86_console_control(&console, &platform, BASE + ARGS, &argc, &value) == 1);
    CHECK(argc == 2 && value == expected);
}

static int host(void *unused, uint32_t target, uint32_t args, uint32_t *argc, uint32_t *value)
{
    (void)unused;
    (void)args;
    CHECK(target == 123);
    raise(SIGINT);
    CHECK(r86_console_poll(&console));
    *argc = 0;
    *value = 42;
    return 1;
}

int main(void)
{
    const unsigned char entry[] = {0xff, 0x15,0,0,0,0, 0xc3};
    /* Get the delivered event from the stdcall frame, save it and return TRUE. */
    const unsigned char handler[] = {0x8b,0x44,0x24,4, 0xa3,0,0,0,0, 0xb8,1,0,0,0, 0xc2,4,0};
    memcpy(bytes, entry, sizeof entry);
    memcpy(bytes + CALLBACK, handler, sizeof handler);
    r86_put_u32(bytes + 2, BASE + SLOT);
    r86_put_u32(bytes + CALLBACK + 5, BASE + SEEN);
    r86_put_u32(bytes + SLOT, 123);
    r86_put_u32(bytes + SEEN, UINT32_MAX);
    CHECK(r86_win86_bind_section(BASE, bytes, sizeof bytes, 192, (R86CodeRange){0,64}));
    r86_win86_set_imports(host, NULL);
    configure(BASE + CALLBACK, 1, 1);
    CHECK(EmuExecute(BASE, 0) == 42 && pe_u32(bytes + SEEN) == 0);
    configure(0, 1, 1);
    r86_put_u32(bytes + SEEN, 19);
    CHECK(EmuExecute(BASE, 0) == 42 && pe_u32(bytes + SEEN) == 19);
    configure(0, 0, 1);
    configure(BASE + CALLBACK, 0, 1);
    configure(BASE + CALLBACK, 0, 0);
    CHECK(platform.last_error == 87 && !console.installed);
    r86_win86_unbind();
    puts("PASS: host interrupt reaches the registered guest stdcall handler");
    return 0;
}
