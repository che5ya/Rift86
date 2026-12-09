/* GDI+ flat ABI. Native tokens and the host notification functions remain
 * process-local. The two PE32 function pointers are normal import thunks. */
#include "gdiplus_internal.h"
#include "pe_bytes.h"
#include <stdlib.h>
#include <string.h>

typedef struct R86GdipHook {
    struct R86GdipHook *next;
    uintptr_t native;
    uint32_t id;
} R86GdipHook;
struct R86GdipSession {
    R86GdipSession *next;
    R86GdipHook *hooks;
    uintptr_t native;
    uint32_t id;
    int notifications;
#ifdef _WIN32
    int (WINAPI *hook)(ULONG_PTR *);
    void (WINAPI *unhook)(ULONG_PTR);
#endif
};

uint32_t r86_gdiplus_new_id(R86GdiPlus *b)
{
    if (!b->next_id) b->next_id = 0x7d000000;
    return b->next_id < 0x7e000000 ? b->next_id++ : 0;
}

int r86_gdiplus_args(R86GdipCall *c, uint32_t va, uint32_t *argc, unsigned count)
{
    const uint8_t *frame = r86_process_span(c->bridge->platform->process, va, count * 4u, 0);
    if (*argc < count || !frame) return r86_gdiplus_fault(c, va);
    for (unsigned i = 0; i < count; ++i) c->a[i] = pe_u32(frame + i * 4);
    *argc = count;
    return 1;
}

static void close_session(R86GdiPlus *b, R86GdipSession *s)
{
    while (s->hooks) {
        R86GdipHook *h = s->hooks;
        s->hooks = h->next;
#ifdef _WIN32
        s->unhook(h->native);
#endif
        free(h);
    }
#ifdef _WIN32
    typedef void (WINAPI *Shutdown)(ULONG_PTR);
    Shutdown shutdown = GDIP_PROC(b, Shutdown, "GdiplusShutdown");
    shutdown(s->native);
#else
    (void)b;
#endif
    free(s);
}

#ifdef _WIN32
typedef struct { UINT32 version; void *debug; BOOL no_background, no_codecs; } NativeStartup;

static int host_startup(R86GdiPlus *b, R86GdipSession *s, BOOL no_codecs)
{
    typedef struct {
        int (WINAPI *hook)(ULONG_PTR *);
        void (WINAPI *unhook)(ULONG_PTR);
    } NativeOutput;
    typedef int (WINAPI *Startup)(ULONG_PTR *, const NativeStartup *, NativeOutput *);
    if (!b->module)
        b->module = (uintptr_t)LoadLibraryExW(L"gdiplus.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!b->module) return GDIP_WIN32_ERROR;
    Startup start = GDIP_PROC(b, Startup, "GdiplusStartup");
    if (!start || !GetProcAddress((HMODULE)b->module, "GdiplusShutdown")) return GDIP_NOT_IMPLEMENTED;
    NativeStartup input = {1, NULL, s->notifications, no_codecs};
    NativeOutput output = {0};
    ULONG_PTR native = 0;
    int status = start(&native, &input, s->notifications ? &output : NULL);
    s->native = native;
    s->hook = output.hook;
    s->unhook = output.unhook;
    return status;
}
#else
static int host_startup(R86GdiPlus *b, R86GdipSession *s, int no_codecs)
{
    (void)b; (void)s; (void)no_codecs;
    return GDIP_OK; /* The headless route tests the PE32 token and call ABI. */
}
#endif

static int on_initial_thread(const R86GdiPlus *b)
{
    return b->initial_thread == b->platform->thread_id;
}

static int publish_notifications(R86Process *p, uint8_t *out)
{
    uint32_t hook = r86_process_import("gdiplus.dll", R86_GDIPLUS_HOOK, 0);
    uint32_t unhook = r86_process_import("gdiplus.dll", R86_GDIPLUS_UNHOOK, 0);
    if (!hook || !unhook) return 0;
    r86_put_u32(out, hook);
    r86_put_u32(out + 4, unhook);
    r86_import_target_add(&p->cfg_dynamic_imports, hook);
    r86_import_target_add(&p->cfg_dynamic_imports, unhook);
    return 1;
}

static int startup(R86GdipCall *c)
{
    R86GdiPlus *b = c->bridge;
    R86Process *p = b->platform->process;
    if (!c->a[0] || !c->a[1]) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    uint8_t *token = r86_process_span(p, c->a[0], 4, 1);
    const uint8_t *input = r86_process_span(p, c->a[1], 16, 0);
    if (!token || !input) return r86_gdiplus_fault(c, !token ? c->a[0] : c->a[1]);
    if (pe_u32(input) != 1) return r86_gdiplus_return(c, GDIP_VERSION_UNSUPPORTED);
    if (pe_u32(input + 4)) return r86_gdiplus_return(c, GDIP_NOT_IMPLEMENTED);
    int notifications = pe_u32(input + 8) != 0;
    int no_codecs = pe_u32(input + 12) != 0;
    uint8_t *out = c->a[2] ? r86_process_span(p, c->a[2], 8, 1) : NULL;
    if (c->a[2] && !out) return r86_gdiplus_fault(c, c->a[2]);
    if (notifications && !out) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    if (notifications && !on_initial_thread(b)) return r86_gdiplus_return(c, GDIP_NOT_IMPLEMENTED);
    R86GdipSession *s = calloc(1, sizeof *s);
    if (!s) return r86_gdiplus_return(c, GDIP_OUT_OF_MEMORY);
    s->id = r86_gdiplus_new_id(b);
    s->notifications = notifications;
    int status = s->id ? host_startup(b, s, no_codecs) : GDIP_OUT_OF_MEMORY;
    if (status != GDIP_OK) {
        free(s);
        return r86_gdiplus_return(c, status);
    }
    if (out) {
        if (notifications && !publish_notifications(p, out)) {
            close_session(b, s);
            return r86_gdiplus_return(c, GDIP_GENERIC_ERROR);
        }
        if (!notifications) memset(out, 0, 8);
    }
    s->next = b->sessions;
    b->sessions = s;
    r86_put_u32(token, s->id);
    return r86_gdiplus_return(c, GDIP_OK);
}

static void shutdown(R86GdiPlus *b, uint32_t id)
{
    R86GdipSession **slot = &b->sessions;
    while (*slot && (*slot)->id != id) slot = &(*slot)->next;
    R86GdipSession *s = *slot;
    if (!s || (s->notifications && !on_initial_thread(b))) return;
    *slot = s->next;
    if (!b->sessions) r86_gdiplus_dispose_objects(b);
    close_session(b, s);
}

static int notification_hook(R86GdipCall *c)
{
    R86GdiPlus *b = c->bridge;
    R86GdipSession *s = b->sessions;
    while (s && !s->notifications) s = s->next;
    if (!s || !on_initial_thread(b)) return r86_gdiplus_return(c, GDIP_WRONG_STATE);
    if (!c->a[0]) return r86_gdiplus_return(c, GDIP_INVALID_PARAMETER);
    uint8_t *out = r86_process_span(b->platform->process, c->a[0], 4, 1);
    if (!out) return r86_gdiplus_fault(c, c->a[0]);
    R86GdipHook *h = calloc(1, sizeof *h);
    if (!h) return r86_gdiplus_return(c, GDIP_OUT_OF_MEMORY);
    h->id = r86_gdiplus_new_id(b);
    int status = h->id ? GDIP_OK : GDIP_OUT_OF_MEMORY;
#ifdef _WIN32
    ULONG_PTR native = 0;
    if (status == GDIP_OK) status = s->hook && s->unhook ? s->hook(&native) : GDIP_WRONG_STATE;
    h->native = native;
#endif
    if (status != GDIP_OK) {
        free(h);
        return r86_gdiplus_return(c, status);
    }
    h->next = s->hooks;
    s->hooks = h;
    r86_put_u32(out, h->id);
    return r86_gdiplus_return(c, GDIP_OK);
}

static void notification_unhook(R86GdiPlus *b, uint32_t id)
{
    if (!on_initial_thread(b)) return;
    for (R86GdipSession *s = b->sessions; s; s = s->next) {
        R86GdipHook **slot = &s->hooks;
        while (*slot && (*slot)->id != id) slot = &(*slot)->next;
        R86GdipHook *h = *slot;
        if (!h) continue;
        *slot = h->next;
#ifdef _WIN32
        s->unhook(h->native);
#endif
        free(h);
        return;
    }
}

static int guest_memory(R86GdipCall *c, bool alloc)
{
    R86Process *p = c->bridge->platform->process;
    if (alloc) return r86_gdiplus_return(c, r86_process_alloc_local(p, c->a[0]));
    if (c->a[0] && !r86_process_free_local(p, c->a[0])) return r86_gdiplus_fault(c, c->a[0]);
    return r86_gdiplus_return(c, 0);
}

int r86_gdiplus_dispatch(R86GdiPlus *b, const R86ProcessImport *s, uint32_t va,
                         uint32_t *argc, uint32_t *value)
{
    if (!r86_same_dll(s->dll, "gdiplus.dll")) return 0;
    R86GdipCall c = {.bridge = b, .value = value};
    if (!strcmp(s->name, "GdiplusStartup"))
        return r86_gdiplus_args(&c, va, argc, 3) < 0 ? -1 : startup(&c);
    bool alloc = !strcmp(s->name, "GdipAlloc");
    if (alloc || !strcmp(s->name, "GdipFree"))
        return r86_gdiplus_args(&c, va, argc, 1) < 0 ? -1 : guest_memory(&c, alloc);
    int stop = !strcmp(s->name, "GdiplusShutdown"), hook = !strcmp(s->name, R86_GDIPLUS_HOOK);
    int unhook = !strcmp(s->name, R86_GDIPLUS_UNHOOK);
    if (!stop && !hook && !unhook) {
        int result = r86_gdiplus_drawing(&c, s->name, va, argc);
        if (result) return result;
#ifdef _WIN32
        return r86_gdiplus_paths(&c, s->name, va, argc);
#else
        return 0;
#endif
    }
    if (r86_gdiplus_args(&c, va, argc, 1) < 0) return -1;
    if (hook) return notification_hook(&c);
    if (stop) shutdown(b, c.a[0]);
    else notification_unhook(b, c.a[0]);
    return r86_gdiplus_return(&c, 0); /* Shutdown and unhook return void. */
}

void r86_gdiplus_close(R86GdiPlus *b)
{
    r86_gdiplus_dispose_objects(b);
    while (b->sessions) {
        R86GdipSession *s = b->sessions;
        b->sessions = s->next;
        close_session(b, s);
    }
#ifdef _WIN32
    if (b->module) FreeLibrary((HMODULE)b->module);
#endif
}
