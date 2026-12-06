/* Exercise invalid input only against Rift86's bounded guest-memory bridge. */
#include "bstr_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s failed\n", __func__, __LINE__, #expr); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++)
        p[i] = (uint8_t)(value >> (8 * i));
}

static uint32_t allocate(R86BstrBridge *bridge, uint32_t units)
{
    const R86PeImage *image = bridge->image;
    uint32_t argc = 2, value = 0;
    put32(image->bytes, image->base + 12);
    put32(image->bytes + 4, units);
    CHECK(r86_sys_alloc_string_len(bridge, image->base, &argc, &value) == 1);
    CHECK(argc == 2);
    return value;
}

static void release(R86BstrBridge *bridge, uint32_t address, int expected)
{
    const R86PeImage *image = bridge->image;
    uint32_t argc = 1, fault = 0;
    put32(image->bytes, address);
    CHECK(r86_sys_free_string(bridge, image->base, &argc, &fault) == expected);
    CHECK(argc == 1);
    if (expected < 0)
        CHECK(fault == address);
}

int main(void)
{
    uint8_t bytes[64] = {0};
    R86PeImage image = {.base = 0x10000, .bytes = bytes, .size = sizeof bytes,
                        .image_size = 32, .heap_size = 16};
    R86BstrBridge bridge = {.image = &image};
    static const uint8_t source[10] = {'a', 0, 'b', 0, 'c', 0, 'd', 0, 'e', 0};
    memcpy(bytes + 12, source, sizeof source);
    uint32_t live = allocate(&bridge, 5);  /* Fills the 16-byte arena. */
    CHECK(live >= image.base + image.image_size + 4);
    CHECK(live - image.base <= sizeof bytes - sizeof source);

    release(&bridge, image.base + 12, -1);  /* Ordinary PE data is not a BSTR. */
    release(&bridge, live + 2, -1);         /* Interior pointer. */
    CHECK(memcmp(bytes + (live - image.base), source, sizeof source) == 0);
    CHECK(allocate(&bridge, 0) == 0);       /* Failed releases did not reclaim it. */

    uint32_t argc = 1, length = 0;
    put32(bytes, live);
    CHECK(r86_sys_string_len(&bridge, image.base, &argc, &length) == 1);
    CHECK(length == 5 && argc == 1);
    put32(bytes + (live - image.base - 4), UINT32_MAX); /* Forged guest prefix. */
    CHECK(r86_sys_string_len(&bridge, image.base, &argc, &length) == -1 && length == live);
    uint32_t copy = UINT32_MAX;
    CHECK(r86_bstr_clone(&bridge, live, &copy) == -1 && copy == 0);
    argc = 0;
    CHECK(r86_sys_string_len(&bridge, image.base, &argc, &length) == -1 && length == image.base);
    argc = 1;
    CHECK(r86_sys_string_len(&bridge, image.base + 63, &argc, &length) == -1 &&
          length == image.base + 63);

    release(&bridge, live, 1);
    release(&bridge, live, -1);             /* A second release must be rejected. */
    uint32_t next = allocate(&bridge, 5);
    CHECK(next != 0);
    release(&bridge, next, 1);
    r86_bstr_bridge_close(&bridge);
    puts("PASS: SysFreeString rejects invalid guest pointers and preserves live allocations");
    return EXIT_SUCCESS;
}
