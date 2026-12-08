/* Toolhelp reports the guest's mapped PE image and guest addresses. */
#include "process_snapshot.h"
#include "platform_internal.h"
#include "pe_bytes.h"

#include <string.h>

#define SNAPSHOT_BASE UINT32_C(0x7c000000)
#define SNAPSHOT_SERIAL_MAX UINT32_C(0x00ffffff)
enum { SNAP_MODULE = 8, SNAP_MODULE_32 = 16, MODULE_ENTRY_BYTES = 1064 };

typedef enum { CREATE, FIRST, NEXT, CLOSE, SNAP_OPS } SnapshotOp;
static const struct { const char *name; unsigned words; } exports[SNAP_OPS] = {
    [CREATE] = {"CreateToolhelp32Snapshot", 2}, [FIRST] = {"Module32FirstW", 2},
    [NEXT] = {"Module32NextW", 2}, [CLOSE] = {"CloseHandle", 1}
};

typedef struct {
    R86SnapshotBridge *bridge;
    uint32_t a[2];
    uint32_t *value;
} SnapshotCall;

static SnapshotOp operation(const char *name)
{
    for (SnapshotOp op = CREATE; op < SNAP_OPS; ++op)
        if (!strcmp(exports[op].name, name)) return op;
    return SNAP_OPS;
}

int r86_snapshot_supported(const char *name)
{
    return operation(name) < CLOSE;
}

static int fail(SnapshotCall *c, uint32_t error, uint32_t result)
{
    c->bridge->platform->last_error = error;
    *c->value = result;
    return 1;
}

static uint8_t *span(SnapshotCall *c, uint32_t va, size_t size, int writing)
{
    uint8_t *p = r86_process_span(c->bridge->platform->process, va, size, writing);
    if (!p) *c->value = va;
    return p;
}

static int create(SnapshotCall *c)
{
    uint32_t flags = c->a[0] & ~UINT32_C(0x80000000); /* TH32CS_INHERIT. */
    if (!flags || (flags & ~(uint32_t)(SNAP_MODULE | SNAP_MODULE_32)) ||
        (c->a[1] && c->a[1] != r86_platform_current_id(false)))
        return fail(c, 87, UINT32_MAX);
    R86SnapshotBridge *bridge = c->bridge;
    if (bridge->serial == SNAPSHOT_SERIAL_MAX) return fail(c, 1450, UINT32_MAX);
    for (unsigned i = 0; i < sizeof bridge->slots / sizeof bridge->slots[0]; ++i) {
        R86ModuleSnapshot *slot = bridge->slots + i;
        if (slot->id) continue;
        *slot = (R86ModuleSnapshot){.id=SNAPSHOT_BASE + ++bridge->serial};
        *c->value = slot->id;
        return 1;
    }
    return fail(c, 4, UINT32_MAX);
}

static R86ModuleSnapshot *lookup(SnapshotCall *c)
{
    R86SnapshotBridge *bridge = c->bridge;
    if ((c->a[0] & ~SNAPSHOT_SERIAL_MAX) != SNAPSHOT_BASE) return NULL;
    for (unsigned i = 0; i < sizeof bridge->slots / sizeof bridge->slots[0]; ++i)
        if (bridge->slots[i].id == c->a[0]) return bridge->slots + i;
    return NULL;
}

static int copy_module_path(SnapshotCall *c, uint8_t *module)
{
    const uint32_t va = c->bridge->platform->process->module_name_w;
    unsigned leaf = 0, length = 0;
    uint8_t path[2 * R86_PATH_UNITS];
    for (; length < R86_PATH_UNITS; ++length) {
        if (va > UINT32_MAX - 2 * length) return fail(c, 206, 0);
        const uint8_t *unit = span(c, va + 2 * length, 2, 0);
        if (!unit) return -1;
        uint16_t value = pe_u16(unit);
        memcpy(path + 2 * length, unit, 2);
        if (!value) break;
        if (value == '\\' || value == '/') leaf = length + 1;
    }
    if (length == R86_PATH_UNITS || length - leaf >= 256) return fail(c, 206, 0);
    memcpy(module + 32, path + 2 * leaf, 2 * (length - leaf + 1));
    memcpy(module + 544, path, 2 * (length + 1));
    *c->value = 1;
    return 1;
}

static int first(SnapshotCall *c, R86ModuleSnapshot *slot)
{
    const uint8_t *size = span(c, c->a[1], 4, 0);
    if (!size) return -1;
    if (pe_u32(size) < MODULE_ENTRY_BYTES) return fail(c, 24, 0);
    uint8_t *out = span(c, c->a[1], MODULE_ENTRY_BYTES, 1);
    if (!out) return -1;
    const R86PeImage *image = c->bridge->platform->image;
    uint32_t fields[] = {MODULE_ENTRY_BYTES, 1, r86_platform_current_id(false),
                         0xffff, 0xffff, image->base, image->image_size, image->base};
    uint8_t module[MODULE_ENTRY_BYTES] = {0};
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i)
        r86_put_u32(module + 4 * i, fields[i]);
    int status = copy_module_path(c, module);
    if (status > 0 && *c->value) {
        memcpy(out, module, sizeof module);
        slot->consumed = 1;
    }
    return status;
}

int r86_snapshot_dispatch(R86SnapshotBridge *bridge, const char *name, uint32_t args_va,
                           uint32_t *argc, uint32_t *value)
{
    SnapshotOp op = operation(name);
    if (op == SNAP_OPS) return 0;
    SnapshotCall c = {.bridge=bridge, .value=value};
    unsigned words = exports[op].words;
    const uint8_t *frame = span(&c, args_va, words * 4, 0);
    if (!frame || *argc < words) { *value = args_va; return -1; }
    for (unsigned i = 0; i < words; ++i) c.a[i] = pe_u32(frame + 4 * i);
    if (op == CLOSE && (c.a[0] & ~SNAPSHOT_SERIAL_MAX) != SNAPSHOT_BASE) return 0;
    *argc = words;
    if (op == CREATE) return create(&c);
    R86ModuleSnapshot *slot = lookup(&c);
    if (!slot) return fail(&c, 6, 0);
    if (op == CLOSE) { slot->id = 0; *value = 1; return 1; }
    if (op == FIRST || !slot->consumed) return first(&c, slot);
    return fail(&c, 18, 0); /* ERROR_NO_MORE_FILES */
}
