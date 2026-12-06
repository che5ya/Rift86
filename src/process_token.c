/* The guest models a restricted, non-elevated primary token with no privileges.
 * All handles refer to that same guest token. No native token is opened. */
#include "process_token.h"
#include "pe_bytes.h"

#include <stdlib.h>
#include <string.h>

#define TOKEN_BASE UINT32_C(0x73000000)
#define MAX_SERIAL UINT32_C(0x00ffffff)
enum { QUERY = 0x08, ADJUST = 0x20, MAX_ALLOWED = 0x02000000 };
struct R86TokenHandle {
    uint32_t id, access;
    R86TokenHandle *next;
};

typedef enum { OPEN, LOOKUP, ADJUST_PRIVILEGES, INFORMATION, CLOSE } Operation;
static const struct { const char *name; unsigned argc; } exports[] = {
    [OPEN] = {"OpenProcessToken", 3}, [LOOKUP] = {"LookupPrivilegeValueW", 3},
    [ADJUST_PRIVILEGES] = {"AdjustTokenPrivileges", 6}, [INFORMATION] = {"GetTokenInformation", 5},
    [CLOSE] = {"CloseHandle", 1}
};
typedef struct {
    R86TokenBridge *bridge;
    uint32_t args[6];
    uint32_t *value;
} TokenCall;

int r86_token_supported(const char *name)
{
    for (unsigned i = OPEN; i < CLOSE; ++i)
        if (!strcmp(name, exports[i].name)) return 1;
    return 0;
}

static int failed(TokenCall *c, uint32_t error)
{
    c->bridge->platform->last_error = error;
    *c->value = 0;
    return 1;
}

static uint8_t *span(TokenCall *c, uint32_t va, size_t size, int writing)
{
    uint8_t *p = r86_process_span(c->bridge->platform->process, va, size, writing);
    if (!p) *c->value = va;
    return p;
}

static int open_token(TokenCall *c)
{
    if (c->args[0] != UINT32_MAX) return failed(c, 6); /* current process pseudohandle */
    uint32_t access = c->args[1];
    if (access & ~(uint32_t)(QUERY | ADJUST | MAX_ALLOWED)) return failed(c, 5);
    if (access & MAX_ALLOWED) access = QUERY | ADJUST;
    uint8_t *out = span(c, c->args[2], 4, 1);
    if (!out) return -1;
    if (c->bridge->serial == MAX_SERIAL) return failed(c, 1450);
    R86TokenHandle *h = malloc(sizeof *h);
    if (!h) return failed(c, 8);
    *h = (R86TokenHandle){TOKEN_BASE + ++c->bridge->serial, access, c->bridge->handles};
    c->bridge->handles = h;
    r86_put_u32(out, h->id);
    return 1;
}

/* Well-known local LUID assignments from Windows NT through Windows 8.1. */
static const char *const privileges[] = {
    "SeCreateTokenPrivilege", "SeAssignPrimaryTokenPrivilege", "SeLockMemoryPrivilege",
    "SeIncreaseQuotaPrivilege", "SeMachineAccountPrivilege", "SeTcbPrivilege",
    "SeSecurityPrivilege", "SeTakeOwnershipPrivilege", "SeLoadDriverPrivilege",
    "SeSystemProfilePrivilege", "SeSystemtimePrivilege", "SeProfileSingleProcessPrivilege",
    "SeIncreaseBasePriorityPrivilege", "SeCreatePagefilePrivilege", "SeCreatePermanentPrivilege",
    "SeBackupPrivilege", "SeRestorePrivilege", "SeShutdownPrivilege", "SeDebugPrivilege",
    "SeAuditPrivilege", "SeSystemEnvironmentPrivilege", "SeChangeNotifyPrivilege",
    "SeRemoteShutdownPrivilege", "SeUndockPrivilege", "SeSyncAgentPrivilege",
    "SeEnableDelegationPrivilege", "SeManageVolumePrivilege", "SeImpersonatePrivilege",
    "SeCreateGlobalPrivilege", "SeTrustedCredManAccessPrivilege", "SeRelabelPrivilege",
    "SeIncreaseWorkingSetPrivilege", "SeTimeZonePrivilege", "SeCreateSymbolicLinkPrivilege"
};

static int lookup(TokenCall *c)
{
    if (c->args[0]) {
        const uint8_t *server = span(c, c->args[0], 2, 0);
        if (!server) return -1;
        if (pe_u16(server)) return failed(c, 53); /* only the local system */
    }
    char name[48];
    for (unsigned i = 0; i < sizeof name; ++i) {
        const uint8_t *p = span(c, c->args[1] + 2*i, 2, 0);
        if (!p) return -1;
        uint16_t unit = pe_u16(p);
        if (unit > 127 || i == sizeof name - 1) return failed(c, 1313);
        name[i] = (char)unit;
        if (!unit) break;
    }
    for (unsigned i = 0; i < sizeof privileges / sizeof privileges[0]; ++i) {
        if (!r86_same_dll(name, privileges[i])) continue;
        uint8_t *out = span(c, c->args[2], 8, 1);
        if (!out) return -1;
        r86_put_u32(out, i + 2);
        r86_put_u32(out + 4, 0);
        return 1;
    }
    return failed(c, 1313); /* ERROR_NO_SUCH_PRIVILEGE */
}

static int adjust(TokenCall *c, uint32_t access)
{
    if (!(access & ADJUST) || (c->args[4] && !(access & QUERY))) return failed(c, 5);
    uint32_t count = 0;
    if (!c->args[1]) {
        if (!c->args[2]) return failed(c, 87);
        const uint8_t *state = span(c, c->args[2], 4, 0);
        if (!state) return -1;
        count = pe_u32(state);
        uint64_t bytes = UINT64_C(4) + (uint64_t)count * 12;
        if (bytes > UINT32_MAX) return failed(c, 87);
        if (!span(c, c->args[2], (size_t)bytes, 0)) return -1;
    }
    if (c->args[4]) {
        uint8_t *len = span(c, c->args[5], 4, 1);
        if (!len) return -1;
        if (c->args[3] < 4) { r86_put_u32(len, 4); return failed(c, 122); }
        uint8_t *prior = span(c, c->args[4], 4, 1);
        if (!prior) return -1;
        r86_put_u32(prior, 0); /* No privilege attributes changed. */
        r86_put_u32(len, 4);
    }
    c->bridge->platform->last_error = count ? 1300 : 0; /* ERROR_NOT_ALL_ASSIGNED */
    return 1;
}

static int information(TokenCall *c, uint32_t access)
{
    if (!(access & QUERY)) return failed(c, 5);
    uint32_t answer;
    switch (c->args[1]) {
    case 3: case 20: answer = 0; break; /* TokenPrivileges count, TokenElevation */
    case 8: case 18: case 21: answer = 1; break; /* Primary, default elevation, restricted */
    default: return 0; /* No synthetic SIDs or security descriptors. */
    }
    uint8_t *len = span(c, c->args[4], 4, 1);
    if (!len) return -1;
    if (c->args[3] < 4) { r86_put_u32(len, 4); return failed(c, 122); }
    uint8_t *out = span(c, c->args[2], 4, 1);
    if (!out) return -1;
    r86_put_u32(len, 4);
    r86_put_u32(out, answer);
    return 1;
}

static int handle(TokenCall *c, Operation op)
{
    R86TokenHandle **link = &c->bridge->handles;
    while (*link && (*link)->id != c->args[0]) link = &(*link)->next;
    R86TokenHandle *h = *link;
    if (!h) return failed(c, 6);
    if (op == ADJUST_PRIVILEGES) return adjust(c, h->access);
    if (op == INFORMATION) return information(c, h->access);
    *link = h->next;
    free(h);
    return 1;
}

int r86_token_dispatch(R86TokenBridge *bridge, const char *name, uint32_t args_va,
                       uint32_t *argc, uint32_t *value)
{
    for (unsigned i = OPEN; i <= CLOSE; ++i) {
        if (strcmp(name, exports[i].name)) continue;
        TokenCall c = {.bridge = bridge, .value = value};
        unsigned n = exports[i].argc;
        const uint8_t *raw = span(&c, args_va, 4*n, 0);
        if (!raw || *argc < n) { *value = args_va; return -1; }
        for (unsigned a = 0; a < n; ++a) c.args[a] = pe_u32(raw + 4*a);
        if (i == CLOSE && (c.args[0] & UINT32_C(0xff000000)) != TOKEN_BASE) return 0;
        *argc = n;
        *value = 1;
        if (i == OPEN) return open_token(&c);
        if (i == LOOKUP) return lookup(&c);
        return handle(&c, (Operation)i);
    }
    return 0;
}

void r86_token_close(R86TokenBridge *bridge)
{
    while (bridge->handles) {
        R86TokenHandle *h = bridge->handles;
        bridge->handles = h->next;
        free(h);
    }
}
