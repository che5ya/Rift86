#include "process_thread_internal.h"
#include "platform_internal.h"
#include "win86_adapter.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

static void activate(R86ThreadBridge *bridge, R86GuestThread *thread)
{
    bridge->current = thread;
    bridge->platform->last_error = thread->last_error;
    bridge->platform->thread_tls = thread->tls;
    bridge->platform->thread_id = thread->id;
}

static void clear_tls(void *context, uint32_t slot)
{
    R86ThreadBridge *bridge = context;
    for (R86GuestThread *thread = bridge->workers; thread; thread = thread->next)
        thread->tls[slot] = 0;
}

bool r86_threads_init(R86ThreadBridge *bridge)
{
    bridge->gate = r86_thread_gate_create();
    if (!bridge->gate) return false;
    uint32_t error = 0;
    R86EventRequest event = {.manual = true};
    bridge->initial.done_event = r86_event_host_open(&bridge->completion, &event, &error);
    if (!bridge->initial.done_event) {
        r86_thread_gate_close(bridge->gate);
        bridge->gate = NULL;
        return false;
    }
    r86_thread_gate_lock(bridge->gate);
    bridge->initial.id = r86_platform_current_id(true);
    activate(bridge, &bridge->initial);
    bridge->platform->thread_context = bridge;
    bridge->platform->thread_pause = r86_threads_pause;
    bridge->platform->thread_clear_tls = clear_tls;
    return true;
}

int r86_threads_continue(R86ThreadBridge *bridge)
{
    if (!bridge->gate) return 1;
    const R86Process *process = bridge->platform->process;
    if (!bridge->stopping && !process->exited && bridge->failure.status == R86_RETURNED) return 1;
    r86_win86_exit(process->exited ? process->exit_code : 1);
    return 0;
}

int r86_threads_pause(void *context, uint32_t milliseconds)
{
    R86ThreadBridge *bridge = context;
    if (!r86_threads_continue(bridge)) return 0;
    R86GuestThread *self = bridge->current;
    self->last_error = bridge->platform->last_error;
    r86_thread_gate_unlock(bridge->gate);
    r86_thread_host_sleep(milliseconds);
    r86_thread_gate_lock(bridge->gate);
    activate(bridge, self);
    return r86_threads_continue(bridge);
}

R86GuestThread *r86_thread_lookup(R86ThreadBridge *bridge, uint32_t handle)
{
    for (R86GuestThread *thread = bridge->workers; thread; thread = thread->next)
        if (thread->handle == handle && !thread->closed) return thread;
    return NULL;
}

uintptr_t r86_threads_wait_handle(R86ThreadBridge *bridge, uint32_t handle)
{
    if (!bridge) return 0;
    R86GuestThread *thread = handle == R86_CURRENT_THREAD ? bridge->current : r86_thread_lookup(bridge, handle);
    return thread ? thread->done_event : 0;
}

static bool bind_worker(R86GuestThread *thread)
{
    R86ThreadBridge *bridge = thread->bridge;
    const R86PeImage *image = bridge->platform->image;
    R86CodeRange code = {image->code_rva, image->code_size};
    size_t initial_stack = image->image_size + image->heap_size + image->process_size;
    if (!r86_win86_bind_section(image->base, image->bytes, image->size, initial_stack, code) ||
        !r86_thread_memory_bind(&thread->memory)) return false;
    r86_win86_set_imports(bridge->dispatch, bridge->context);
    r86_win86_set_checkpoint(bridge->checkpoint);
    r86_win86_set_step_limit(bridge->step_limit);
    return !image->cfg_slot || r86_win86_set_guard(image->cfg_slot, bridge->guard);
}

static R86Win86Outcome tls_notify(R86GuestThread *thread, uint32_t reason)
{
    const R86PeImage *image = thread->bridge->platform->image;
    R86Win86Outcome outcome = {0};
    for (unsigned i = 0; i < image->tls.callback_count; ++i) {
        outcome = r86_win86_tls_notify(image->tls.callbacks[i], image->base, reason);
        if (outcome.result.status != R86_RETURNED) break;
    }
    return outcome;
}

static R86Win86Outcome run_worker(R86GuestThread *thread)
{
    if (!bind_worker(thread))
        return (R86Win86Outcome){.result={.status=R86_INVALID_ARGUMENT, .instruction_address=thread->proc}};
    R86Win86Outcome outcome = tls_notify(thread, 2); /* DLL_THREAD_ATTACH. */
    if (outcome.result.status != R86_RETURNED) return outcome;
    outcome = r86_win86_thread_start(thread->proc, thread->arg);
    if ((outcome.result.status == R86_RETURNED || outcome.result.status == R86_PROCESS_EXIT) &&
        r86_threads_continue(thread->bridge)) {
        R86Win86Outcome detach = tls_notify(thread, 3); /* DLL_THREAD_DETACH. */
        if (detach.result.status != R86_RETURNED) return detach;
    }
    return outcome;
}

static void worker_entry(void *arg)
{
    R86GuestThread *thread = arg;
    R86ThreadBridge *bridge = thread->bridge;
    r86_thread_gate_lock(bridge->gate);
    activate(bridge, thread);
    if (r86_threads_continue(bridge)) {
        if (bridge->trace) fprintf(stderr, "stage=thread status=begin va=0x%08" PRIx32 "\n", thread->proc);
        R86Win86Outcome out = run_worker(thread);
        thread->exit_code = out.cpu.eax;
        if (out.result.status != R86_RETURNED && out.result.status != R86_PROCESS_EXIT) {
            if (bridge->trace) fputs("stage=thread status=fail\n", stderr);
            if (bridge->failure.status == R86_RETURNED) bridge->failure = out.result;
        } else if (bridge->trace) fputs("stage=thread status=exit\n", stderr);
    }
    r86_win86_unbind();
    r86_thread_memory_release(bridge->platform->process, &thread->memory);
    thread->done = true;
    --bridge->running;
    r86_event_host_signal(thread->done_event, true);
    r86_thread_gate_unlock(bridge->gate);
}

static bool launch(R86GuestThread *thread)
{
    thread->native = r86_thread_host_start(worker_entry, thread);
    if (!thread->native) return false;
    ++thread->bridge->running;
    return true;
}

bool r86_thread_resume(R86GuestThread *thread)
{
    if (!thread->suspended) return true;
    if (!launch(thread)) return false;
    thread->suspended = false;
    return true;
}

static void destroy(R86ThreadBridge *bridge, R86GuestThread *thread)
{
    r86_thread_host_join(thread->native);
    if (thread->done_event) r86_event_host_close(&bridge->completion, thread->done_event);
    r86_thread_memory_release(bridge->platform->process, &thread->memory);
    free(thread->tls);
    free(thread);
}

void r86_thread_reap(R86ThreadBridge *bridge)
{
    R86GuestThread **link = &bridge->workers;
    while (*link) {
        R86GuestThread *thread = *link;
        if (!thread->closed || !thread->done) { link = &thread->next; continue; }
        *link = thread->next;
        --bridge->count;
        destroy(bridge, thread);
    }
}

R86GuestThread *r86_thread_create(R86ThreadBridge *bridge, const R86ThreadRequest *request)
{
    r86_thread_reap(bridge);
    if (bridge->serial == R86_THREAD_SERIAL || bridge->count == 64) return NULL;
    R86GuestThread *thread = calloc(1, sizeof *thread);
    if (!thread) return NULL;
    thread->bridge = bridge;
    thread->handle = R86_THREAD_BASE + ++bridge->serial;
    thread->id = UINT32_C(0x1a000000) + bridge->serial;
    thread->proc = request->proc;
    thread->arg = request->arg;
    thread->suspended = request->suspended;
    thread->tls = calloc(R86_TLS_SLOTS, sizeof *thread->tls);
    uint32_t error = 0;
    R86EventRequest event = {.manual = true};
    thread->done_event = r86_event_host_open(&bridge->completion, &event, &error);
    if (!thread->tls || !thread->done_event ||
        !r86_thread_memory_prepare(bridge->platform->process, &thread->memory, request->stack_bytes) ||
        (!thread->suspended && !launch(thread))) {
        destroy(bridge, thread);
        return NULL;
    }
    thread->next = bridge->workers;
    bridge->workers = thread;
    ++bridge->count;
    return thread;
}

void r86_threads_close(R86ThreadBridge *bridge)
{
    if (!bridge->gate) return;
    bridge->stopping = true;
    r86_thread_gate_unlock(bridge->gate);
    for (R86GuestThread *thread = bridge->workers; thread; thread = thread->next) {
        r86_thread_host_join(thread->native);
        thread->native = NULL;
    }
    while (bridge->workers) {
        R86GuestThread *thread = bridge->workers;
        bridge->workers = thread->next;
        destroy(bridge, thread);
    }
    activate(bridge, &bridge->initial);
    r86_event_host_close(&bridge->completion, bridge->initial.done_event);
    r86_thread_gate_close(bridge->gate);
    bridge->gate = NULL;
}
