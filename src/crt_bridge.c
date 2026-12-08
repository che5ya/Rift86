/* The i386 MSVCRT import boundary uses guest addresses and cdecl throughout. */
#include "crt_internal.h"
#include "win86_adapter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    R86CrtOperation op;
    unsigned args;
} CrtExport;

static const CrtExport exports[] = {
    {"__set_app_type", CRT_APP_TYPE, 1}, {"__p__fmode", CRT_FMODE, 0},
    {"__p__commode", CRT_COMMODE, 0}, {"__p___initenv", CRT_INITENV, 0},
    {"_controlfp", CRT_CONTROLFP, 2}, {"__setusermatherr", CRT_MATHERR, 1},
    {"_initterm", CRT_INITTERM, 2}, {"__getmainargs", CRT_MAINARGS, 5},
    {"__dllonexit", CRT_DLLONEXIT, 3}, {"_lock", CRT_LOCK, 1}, {"_unlock", CRT_UNLOCK, 1},
    {"_ismbblead", CRT_MBBLEAD, 1}, {"_cexit", CRT_CEXIT, 0},
    {"_onexit", CRT_ONEXIT, 1}, {"exit", CRT_EXIT, 1}, {"_exit", CRT_QUICK_EXIT, 1},
    {"qsort", CRT_SORT, 4}, {"malloc", CRT_MALLOC, 1}, {"free", CRT_FREE, 1}, {"realloc", CRT_REALLOC, 2},
    {"??2@YAPAXI@Z", CRT_MALLOC, 1}, {"??3@YAXPAX@Z", CRT_FREE, 1}, /* VC6 new/delete */
    {"memset", CRT_MEMSET, 3}, {"memmove", CRT_MEMMOVE, 3}, {"memcpy", CRT_MEMMOVE, 3},
    {"memcmp", CRT_MEMCMP, 3}, {"strlen", CRT_STRLEN, 1}, {"strcmp", CRT_STRCMP, 2},
    {"strcpy", CRT_STRCPY, 2}, {"strncpy", CRT_STRNCPY, 3}, {"strncat", CRT_STRNCAT, 3},
    {"strncmp", CRT_STRNCMP, 3}, {"strchr", CRT_STRCHR, 2}, {"strstr", CRT_STRSTR, 2},
    {"wcscmp", CRT_WCSCMP, 2}, {"wcsstr", CRT_WCSSTR, 2},
    {"abs", CRT_ABS, 1}, {"isalnum", CRT_ISALNUM, 1}, {"isalpha", CRT_ISALPHA, 1}, {"isdigit", CRT_ISDIGIT, 1},
    {"isupper", CRT_ISUPPER, 1}, {"islower", CRT_ISLOWER, 1}, {"ispunct", CRT_ISPUNCT, 1},
    {"isspace", CRT_ISSPACE, 1}, {"iscntrl", CRT_ISCNTRL, 1},
    {"tolower", CRT_TOLOWER, 1}, {"toupper", CRT_TOUPPER, 1},
    {"_isatty", CRT_ISATTY, 1}, {"_get_osfhandle", CRT_OSFHANDLE, 1},
    {"fputs", CRT_FPUTS, 2}, {"fputc", CRT_FPUTC, 2},
    {"fflush", CRT_FFLUSH, 1}, {"fgetc", CRT_FGETC, 1}
};

int r86_crt_supported(const char *name)
{
    if (!strcmp(name, "sscanf") || !strcmp(name, "swscanf")) return 1;
    for (size_t i = 0; i < sizeof exports / sizeof exports[0]; ++i)
        if (!strcmp(exports[i].name, name))
            return 1;
    return 0;
}

int r86_crt_init(R86CrtBridge *bridge, R86Process *process)
{
    *bridge = (R86CrtBridge){.process = process, .image = process->image,
                             .fp_control = UINT32_C(0x9001f)};
    uint8_t *data = r86_process_span(bridge->process, process->crt, R86_CRT_DATA_BYTES, 1);
    if (!data)
        return 0;
    memset(data, 0, R86_CRT_DATA_BYTES);
    uint32_t command_line = r86_process_ansi_command_line(process);
    if (!command_line) return 0;
    r86_put_u32(data + R86_CRT_ACMDLN, command_line);
    r86_put_u32(data + R86_CRT_NPOS, UINT32_MAX); /* basic_string<char>::npos */
    r86_put_u32(data + R86_CRT_FMODE, 0x4000); /* _O_TEXT */
    r86_put_u32(data + R86_CRT_INITENV, process->envp);
    for (unsigned fd = 0; fd < 3; ++fd) {
        uint8_t *stream = data + R86_CRT_IOB + fd * R86_CRT_FILE_BYTES;
        r86_put_u32(stream + 12, fd == 0 ? 1 : 2); /* _IOREAD / _IOWRT */
        r86_put_u32(stream + 16, fd);
    }
    return 1;
}

void r86_crt_close(R86CrtBridge *bridge)
{
    free(bridge->onexit);
    bridge->onexit = NULL;
    bridge->capacity = bridge->count = 0;
}

static int main_args(R86CrtCall *call)
{
    R86CrtBridge *bridge = call->bridge;
    uint8_t *outputs[3];
    for (unsigned i = 0; i < 3; ++i) {
        outputs[i] = r86_process_span(bridge->process, call->args[i], 4, 1);
        if (!outputs[i])
            return r86_crt_fault(call, call->args[i]);
    }
    const uint8_t *startup = r86_process_span(bridge->process, call->args[4], 4, 0);
    if (!startup)
        return r86_crt_fault(call, call->args[4]);
    if (call->args[3] || pe_u32(startup))
        return 0; /* Wildcard expansion and the C++ new-handler malloc mode. */
    r86_put_u32(outputs[0], bridge->process->argc);
    r86_put_u32(outputs[1], bridge->process->argv);
    r86_put_u32(outputs[2], bridge->process->envp);
    return 1;
}

static int invoke(R86CrtCall *call, uint32_t proc)
{
    R86Win86Outcome outcome = r86_win86_cdecl_callback(proc);
    if (outcome.result.status == R86_RETURNED)
        return 1;
    if (call->bridge->callback_error.status == R86_RETURNED)
        call->bridge->callback_error = outcome.result;
    return 0;
}

static int initterm(R86CrtCall *call)
{
    uint32_t begin = call->args[0], end = call->args[1];
    if (end < begin || (end - begin) % 4)
        return r86_crt_fault(call, end);
    if (begin == end)
        return 1;
    const uint8_t *table = r86_process_span(call->bridge->process, begin, end - begin, 0);
    if (!table)
        return r86_crt_fault(call, begin);
    for (uint32_t at = 0; at < end - begin; at += 4) {
        uint32_t proc = pe_u32(table + at);
        if (proc && !invoke(call, proc))
            return 0;
    }
    return 1;
}

static int register_onexit(R86CrtCall *call)
{
    R86CrtBridge *bridge = call->bridge;
    if (!call->args[0])
        return 1;
    if (bridge->count == bridge->capacity) {
        if (bridge->capacity > SIZE_MAX / (2 * sizeof *bridge->onexit))
            return 1;
        size_t capacity = bridge->capacity ? 2 * bridge->capacity : 16;
        uint32_t *callbacks = realloc(bridge->onexit, capacity * sizeof *callbacks);
        if (!callbacks)
            return 1;
        bridge->onexit = callbacks;
        bridge->capacity = capacity;
    }
    bridge->onexit[bridge->count++] = call->args[0];
    *call->value = call->args[0];
    return 1;
}

static int end_process(R86CrtCall *call)
{
    R86CrtBridge *bridge = call->bridge;
    if (call->op == CRT_EXIT || call->op == CRT_CEXIT) {
        while (bridge->count) {
            uint32_t proc = bridge->onexit[--bridge->count];
            if (!invoke(call, proc))
                return 0;
        }
        fflush(stdout);
        fflush(stderr);
        if (call->op == CRT_CEXIT) return 1;
    }
    bridge->process->exited = 1;
    bridge->process->exit_code = call->args[0];
    r86_win86_exit(call->args[0]);
    return 1;
}

/* __dllonexit appends to the caller's own pair of guest table pointers.
 * This table is distinct from the process-wide list used by _onexit. */
static int dll_onexit(R86CrtCall *call)
{
    R86Process *p = call->bridge->process;
    uint8_t *begin_slot = r86_process_span(p, call->args[1], 4, 1);
    if (!begin_slot) return r86_crt_fault(call, call->args[1]);
    uint8_t *end_slot = r86_process_span(p, call->args[2], 4, 1);
    if (!end_slot) return r86_crt_fault(call, call->args[2]);
    uint32_t begin = pe_u32(begin_slot), end = pe_u32(end_slot), bytes = end - begin;
    if (end < begin || (!begin && end) || bytes % 4 || bytes > UINT32_MAX - 4 ||
        (bytes && !r86_process_span(p, begin, bytes, 0))) return r86_crt_fault(call, begin);
    uint32_t table = r86_process_realloc(p, begin, bytes + 4);
    if (!table) return 1; /* Allocation failure leaves the caller's table intact. */
    uint8_t *last = r86_process_span(p, table + bytes, 4, 1);
    r86_put_u32(last, call->args[0]);
    r86_put_u32(begin_slot, table);
    r86_put_u32(end_slot, table + bytes + 4);
    *call->value = call->args[0];
    return 1;
}

int r86_crt_lock(R86CrtBridge *bridge, R86CrtLock *lock, int enter)
{
    R86PlatformBridge *platform = bridge->platform;
    uint32_t self = platform ? platform->thread_id : 0;
    if (!enter) {
        if (!lock->depth || lock->owner != self) return 0;
        if (!--lock->depth) lock->owner = 0;
        return 1;
    }
    while (lock->depth && lock->owner != self) {
        if (!platform || !platform->thread_pause) return 0;
        if (!platform->thread_pause(platform->thread_context, 1)) return 1;
    }
    if (lock->depth == UINT32_MAX) return 0;
    lock->owner = self;
    ++lock->depth;
    return 1;
}

static int startup(R86CrtCall *call)
{
    R86CrtBridge *bridge = call->bridge;
    uint32_t crt = bridge->process->crt;
    switch (call->op) {
    case CRT_APP_TYPE: bridge->app_type = call->args[0]; break;
    case CRT_MATHERR: bridge->matherr = call->args[0]; break;
    case CRT_CONTROLFP: {
        /* x86 _controlfp leaves the denormal-operand exception mask alone. */
        uint32_t mask = call->args[1] & UINT32_C(0x7031f);
        bridge->fp_control = (bridge->fp_control & ~mask) | (call->args[0] & mask);
        *call->value = bridge->fp_control;
        break;
    }
    case CRT_FMODE: *call->value = crt + R86_CRT_FMODE; break;
    case CRT_COMMODE: *call->value = crt + R86_CRT_COMMODE; break;
    case CRT_INITENV: *call->value = crt + R86_CRT_INITENV; break;
    case CRT_INITTERM: return initterm(call);
    case CRT_MAINARGS: return main_args(call);
    case CRT_ONEXIT: return register_onexit(call);
    case CRT_DLLONEXIT: return dll_onexit(call);
    case CRT_LOCK: case CRT_UNLOCK: {
        uint32_t id = call->args[0];
        if (id >= sizeof bridge->locks / sizeof bridge->locks[0]) return 0;
        return r86_crt_lock(bridge, &bridge->locks[id], call->op == CRT_LOCK);
    }
    case CRT_MBBLEAD: *call->value = r86_process_ansi_lead_byte(call->args[0]); break;
    case CRT_CEXIT: case CRT_EXIT: case CRT_QUICK_EXIT: return end_process(call);
    default: return 0;
    }
    return 1;
}

int r86_crt_dispatch(R86CrtBridge *bridge, const char *name, uint32_t args_va,
                     uint32_t *argc, uint32_t *value)
{
    if (!strcmp(name, "sscanf")) return r86_crt_scan(bridge, 1, args_va, argc, value);
    if (!strcmp(name, "swscanf")) return r86_crt_scan(bridge, 2, args_va, argc, value);
    for (size_t i = 0; i < sizeof exports / sizeof exports[0]; ++i) {
        const CrtExport *item = &exports[i];
        if (strcmp(name, item->name))
            continue;
        R86CrtCall call = {.bridge = bridge, .op = item->op, .value = value};
        const uint8_t *args = r86_process_span(bridge->process, args_va, item->args * 4, 0);
        if (*argc < item->args || (item->args && !args))
            return r86_crt_fault(&call, args_va);
        for (unsigned a = 0; a < item->args; ++a)
            call.args[a] = pe_u32(args + 4*a);
        *argc = 0; /* cdecl caller cleans even when a guest constructor reenters. */
        *value = 0;
        if (call.op <= CRT_QUICK_EXIT)
            return startup(&call);
        if (call.op == CRT_SORT) return r86_crt_sort(&call);
        if (call.op <= CRT_TOUPPER)
            return r86_crt_memory(&call);
        return r86_crt_stdio(&call);
    }
    return 0;
}
