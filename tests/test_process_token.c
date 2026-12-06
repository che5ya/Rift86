#include "process_token.h"
#include "pe_bytes.h"

#include <assert.h>
#include <stdio.h>

#define BASE UINT32_C(0x400000)
static uint8_t bytes[512];
static R86TokenBridge tokens;
static uint32_t value;

static int invoke(const char *name, const uint32_t *args, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) r86_put_u32(bytes + 4*i, args[i]);
    uint32_t argc = n;
    int rc = r86_token_dispatch(&tokens, name, BASE, &argc, &value);
    assert(argc == n);
    return rc;
}

int main(void)
{
    R86PeImage image = {.bytes = bytes, .size = sizeof bytes, .base = BASE};
    R86Process process = {.image = &image};
    R86PlatformBridge platform = {.image = &image, .process = &process};
    tokens.platform = &platform;
    assert(invoke("OpenProcessToken", (uint32_t[]){UINT32_MAX, 0x20, BASE+80}, 3) == 1 && value);
    uint32_t adjust = pe_u32(bytes + 80);
    for (unsigned i = 0; "SeLockMemoryPrivilege"[i]; ++i)
        bytes[100+i*2] = (uint8_t)"SeLockMemoryPrivilege"[i];
    assert(invoke("LookupPrivilegeValueW", (uint32_t[]){0, BASE+100, BASE+164}, 3) == 1 && value);
    assert(pe_u32(bytes + 164) == 4 && !pe_u32(bytes + 168));
    r86_put_u32(bytes + 160, 1);
    r86_put_u32(bytes + 172, 2);
    assert(invoke("AdjustTokenPrivileges", (uint32_t[]){adjust,0,BASE+160,0,0,0}, 6) == 1 && value);
    assert(platform.last_error == 1300);
    assert(invoke("GetTokenInformation", (uint32_t[]){adjust,3,0,0,BASE+184}, 5) == 1 && !value);
    assert(platform.last_error == 5);
    assert(invoke("OpenProcessToken", (uint32_t[]){UINT32_MAX,0x28,BASE+80}, 3) == 1 && value);
    uint32_t query = pe_u32(bytes+80);
    assert(query != adjust);
    assert(invoke("GetTokenInformation", (uint32_t[]){query,3,0,0,BASE+184}, 5) == 1 && !value);
    assert(platform.last_error == 122 && pe_u32(bytes+184) == 4);
    r86_put_u32(bytes+188, 0xffffffff);
    assert(invoke("GetTokenInformation", (uint32_t[]){query,3,BASE+188,4,BASE+184}, 5) == 1 && value);
    assert(pe_u32(bytes+188) == 0);
    assert(invoke("AdjustTokenPrivileges", (uint32_t[]){query,1,0,4,BASE+188,BASE+184}, 6) == 1 && value);
    assert(platform.last_error == 0 && pe_u32(bytes+184) == 4 && !pe_u32(bytes+188));
    assert(invoke("CloseHandle", &adjust, 1) == 1 && value);
    assert(invoke("CloseHandle", &adjust, 1) == 1 && !value && platform.last_error == 6);
    assert(invoke("OpenProcessToken", (uint32_t[]){UINT32_MAX,0x20,BASE+510}, 3) == -1 && value == BASE+510);
    assert(invoke("CloseHandle", (uint32_t[]){0x70000101}, 1) == 0); /* Normal file path. */
    r86_token_close(&tokens);
    puts("PASS: restricted guest token access, lookup, adjustment, query and close");
    return 0;
}
