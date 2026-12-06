#include "file_bridge.h"
#include "file_host.h"
#include "file_imports.h"

#include <stdbool.h>
#include <string.h>

void r86_file_bridge_init(R86FileBridge *bridge, uint8_t *bytes, size_t size, uint32_t base)
{
    *bridge = (R86FileBridge){.bytes = bytes, .size = size, .base = base};
}

void r86_file_bridge_close(R86FileBridge *bridge)
{
    for (size_t i = 0; i < R86_FILE_HANDLES; ++i) {
        if (bridge->handles[i].id) {
            r86_host_close(bridge->handles[i].native);
            bridge->handles[i].id = 0;
        }
    }
}

static uint8_t *span(R86FileBridge *bridge, uint32_t address, uint32_t length)
{
    if (address < bridge->base)
        return NULL;
    size_t offset = address - bridge->base;
    if (offset >= bridge->size || length > bridge->size - offset)
        return NULL;
    return &bridge->bytes[offset];
}

static uint32_t get_word(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_word(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(value >> (8 * i));
}

static int fault(uint32_t *value, uint32_t address)
{
    *value = address;
    return -1;
}

static bool reserved_device(const uint16_t *name, size_t length)
{
    size_t n = 0;
    while (n < length && name[n] != '.')
        ++n;
    while (n && name[n - 1] == ' ')
        --n;
    if (n < 3 || n > 7)
        return false;
    char stem[8] = {0};
    for (size_t i = 0; i < n; ++i) {
        uint16_t c = name[i];
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
        /* Win32 also recognizes COM/LPT followed by superscript 1, 2 or 3. */
        if (c == 0xb9 || c == 0xb2 || c == 0xb3)
            c = '1';
        stem[i] = c <= 0x7f ? (char)c : '?';
    }
    if (n == 4 && stem[3] >= '0' && stem[3] <= '9')
        return !memcmp(stem, "COM", 3) || !memcmp(stem, "LPT", 3);
    static const char *const reserved[] = {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$", "CLOCK$"};
    for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; ++i) {
        if (!strcmp(stem, reserved[i]))
            return true;
    }
    return false;
}

int r86_file_valid_leaf(const uint16_t *name, size_t length)
{
    if (!length || name[length - 1] == ' ' || name[length - 1] == '.')
        return false;
    for (size_t i = 0; i < length; ++i) {
        uint16_t c = name[i];
        if (c < 32 || (c < 128 && strchr("<>:\"/\\|?*", (int)c)))
            return false;
        if (c >= 0xd800 && c <= 0xdfff) {
            if (c > 0xdbff || ++i == length || name[i] < 0xdc00 || name[i] > 0xdfff)
                return false;
        }
    }
    return !reserved_device(name, length);
}

/* The filename is terminated by a UTF-16 NUL in mapped guest memory. */
static int read_leaf(R86FileBridge *bridge, uint32_t address, uint16_t *name, uint32_t *value)
{
    for (uint32_t i = 0; i <= R86_LEAF_UNITS; ++i) {
        if (i * 2 > UINT32_MAX - address)
            return fault(value, UINT32_MAX);
        uint32_t at = address + i * 2;
        const uint8_t *p = span(bridge, at, 2);
        if (!p)
            return fault(value, at);
        name[i] = (uint16_t)(p[0] | (uint16_t)p[1] << 8);
        if (!name[i])
            return r86_file_valid_leaf(name, i);
    }
    return 0;
}

static int create_file(R86FileBridge *bridge, const uint32_t *args, uint32_t *value)
{
    *value = UINT32_MAX; /* INVALID_HANDLE_VALUE */
    if (!args[0] || args[1] != UINT32_C(0x40000000) || args[2] || args[3] ||
        args[4] != 1 || args[5] != 0x80 || args[6])
        return 1;
    uint16_t name[R86_LEAF_UNITS + 1];
    int valid = read_leaf(bridge, args[0], name, value);
    if (valid < 1)
        return valid < 0 ? -1 : 1;

    for (uint32_t i = 0; i < R86_FILE_HANDLES; ++i) {
        R86FileHandle *h = &bridge->handles[i];
        if (!h->id) {
            if (r86_host_create(name, &h->native))
                *value = h->id = i + 1;
            return 1;
        }
    }
    return 1;
}

static R86FileHandle *find_handle(R86FileBridge *bridge, uint32_t handle)
{
    if (handle == 0 || handle > R86_FILE_HANDLES)
        return NULL;
    R86FileHandle *h = &bridge->handles[handle - 1];
    return h->id ? h : NULL;
}

static bool hits_code(R86FileBridge *bridge, uint32_t address, size_t length)
{
    uint64_t start = (uint64_t)bridge->base + bridge->code_rva;
    return bridge->code_size && (uint64_t)address + length > start &&
           address < start + bridge->code_size;
}

static int write_file(R86FileBridge *bridge, const uint32_t *args, uint32_t *value)
{
    *value = 0; /* FALSE */
    if (!args[3])
        return 1;
    uint8_t *count = span(bridge, args[3], 4);
    if (!count || hits_code(bridge, args[3], 4))
        return fault(value, args[3]);

    const uint8_t *data = args[2] && args[1] ? span(bridge, args[1], args[2]) : NULL;
    if (args[2] && args[1] && !data)
        return fault(value, args[1]);

    put_word(count, 0); /* Synchronous WriteFile initializes the out count. */
    R86FileHandle *h = find_handle(bridge, args[0]);
    if (!h || args[4] || (args[2] && !data))
        return 1;
    uint32_t written = 0;
    const uint8_t empty = 0;
    *value = r86_host_write(h->native, data ? data : &empty, args[2], &written);
    put_word(count, written);
    return 1;
}

static int close_handle(R86FileBridge *bridge, uint32_t handle, uint32_t *value)
{
    /* The Win32 current-process pseudo-handle has the same bits as
     * INVALID_HANDLE_VALUE. Closing it outside a debugger succeeds without
     * closing any file, even if CreateFileW just returned those bits. */
    if (handle == UINT32_MAX) {
        *value = 1;
        return 1;
    }
    R86FileHandle *h = find_handle(bridge, handle);
    *value = 0;
    if (h) {
        *value = r86_host_close(h->native);
        h->id = 0;
    }
    return 1;
}

int r86_file_dispatch(void *context, uint32_t target, uint32_t args_va,
                      uint32_t *argc, uint32_t *value)
{
    R86FileBridge *bridge = context;
    uint32_t words;
    switch (target) {
    case R86_API_CREATE_FILE_W: words = 7; break;
    case R86_API_WRITE_FILE:    words = 5; break;
    case R86_API_CLOSE_HANDLE:  words = 1; break;
    default:                    return 0;
    }
    if (*argc < words)
        return fault(value, args_va);
    const uint8_t *frame = span(bridge, args_va, words * 4);
    if (!frame)
        return fault(value, args_va);
    uint32_t args[7];
    for (uint32_t i = 0; i < words; ++i)
        args[i] = get_word(&frame[i * 4]);
    *argc = words;
    if (target == R86_API_CREATE_FILE_W)
        return create_file(bridge, args, value);
    if (target == R86_API_WRITE_FILE)
        return write_file(bridge, args, value);
    return close_handle(bridge, args[0], value);
}
