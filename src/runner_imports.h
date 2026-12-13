#ifndef RIFT86_RUNNER_IMPORTS_H
#define RIFT86_RUNNER_IMPORTS_H

#include "bstr_bridge.h"
#include "crt_bridge.h"
#include "file_bridge.h"
#include "platform_bridge.h"
#include "process_clipboard.h"
#include "process_console.h"
#include "process_event.h"
#include "process_find.h"
#include "process_gdiplus.h"
#include "process_gui.h"
#include "process_icons.h"
#include "process_local.h"
#include "process_mapping.h"
#include "process_monitor.h"
#include "process_registry.h"
#include "process_snapshot.h"
#include "process_thread.h"
#include "process_token.h"
#include "variant_bridge.h"
#include "window_gdi.h"

typedef struct {
    R86BstrBridge bstr;
    R86FileBridge files;
    R86WindowBridge window;
    R86GdiBridge gdi;
    R86GdiPlus gdiplus;
    R86VariantBridge variant;
    R86Process process;
    R86CrtBridge crt;
    R86PlatformBridge platform;
    R86TokenBridge tokens;
    R86Registry registry;
    R86SnapshotBridge snapshots;
    R86EventBridge events;
    R86ThreadBridge threads;
    R86GuiBridge gui;
    R86MonitorBridge monitor;
    R86IconBridge icons;
    R86LocalBridge local;
    R86Clipboard clipboard;
    R86MappingBridge mapping;
    R86Console console;
    R86FindBridge find;
    unsigned char called[512]; /* One bit per reserved process import slot. */
    int trace;
} RunnerImports;

int r86_runner_dispatch(void *context, uint32_t target, uint32_t args_va,
                        uint32_t *argc, uint32_t *value);
void r86_runner_checkpoint(void *context);
#endif
