/* Win86emu shell32_stub (71c723f) declares the four- and five-DWORD stdcall
 * interfaces. The current user's known folders belong to the guest R: mount. */
#include "process_folder.h"
#include "platform_path.h"
#include "file_host.h"
#include "pe_bytes.h"
#include <string.h>

enum { CREATE = 0x8000, DONT_VERIFY = 0x4000, INVALID_ARG = 87 };

static const char *folder_name(uint32_t id)
{
    switch (id) {
    case 0x05: return "Documents";         /* CSIDL_PERSONAL */
    case 0x10: return "Desktop";           /* CSIDL_DESKTOPDIRECTORY */
    case 0x1a: return "AppData\\Roaming";   /* CSIDL_APPDATA */
    case 0x28: return "";                  /* CSIDL_PROFILE */
    default: return NULL;
    }
}

/* Both the directory itself and all parents are checked by the disk bridge.
 * If another caller creates it first, reopen and verify that it is a directory. */
static uint32_t verify_directory(const R86GuestPath *path, int create)
{
    uintptr_t dir;
    uint32_t err = r86_platform_open_dir(path, &dir);
    if (create && (err == 2 || err == 3)) {
        err = r86_platform_mkdir(path);
        if (!err || err == 183) err = r86_platform_open_dir(path, &dir);
    }
    if (err) return err == 2 ? 3 : err; /* ERROR_PATH_NOT_FOUND */
    return r86_host_close(dir) ? 0 : 6;
}

static uint32_t resolve(const char *name, uint32_t flags)
{
    R86GuestPath path = {0};
    if (!(flags & CREATE) && (flags & DONT_VERIFY)) return 0;
    for (unsigned i = 0;; ++i) {
        if (name[i] == '\\' || !name[i]) {
            uint32_t err = verify_directory(&path, flags & CREATE);
            if (err || !name[i]) return err;
        }
        path.name[i] = (uint16_t)(unsigned char)name[i];
    }
}

static void put_path(uint8_t *out, const char *folder)
{
    const char *prefix = "R:\\";
    for (unsigned i = 0; prefix[i]; ++i) { *out++ = (uint8_t)prefix[i]; *out++ = 0; }
    do { *out++ = (uint8_t)*folder; *out++ = 0; } while (*folder++);
}

static int display_name(R86PlatformBridge *b, const uint8_t *args, uint32_t *value)
{
    enum { DISPLAY_NAME = 0x0200, USE_ATTRS = 0x0010, INFO_BYTES = 692 };
    uint32_t flags = pe_u32(args + 16);
    *value = 0;
    if ((flags & ~USE_ATTRS) != DISPLAY_NAME || pe_u32(args + 12) < INFO_BYTES) return 1;
    R86PlatformCall call = {.bridge = b};
    R86GuestPath path = {0};
    uint32_t error = r86_platform_path(&call, pe_u32(args), &path);
    if (call.fault) { *value = call.fault_va; return -1; }
    uint32_t attributes = 0;
    if (!error && !(flags & USE_ATTRS)) error = r86_platform_attributes(&path, &attributes);
    if (error) { b->last_error = error; return 1; }
    uint32_t address = pe_u32(args + 8);
    uint8_t *info = r86_process_span(b->process, address, INFO_BYTES, 1);
    if (!info) { *value = address; return -1; }
    const uint16_t *leaf = path.name;
    for (const uint16_t *it = path.name; *it; ++it)
        if (*it == '\\') leaf = it + 1;
    memset(info, 0, INFO_BYTES);
    for (unsigned i = 0; leaf[i]; ++i) {
        info[12 + 2*i] = (uint8_t)leaf[i];
        info[13 + 2*i] = (uint8_t)(leaf[i] >> 8);
    }
    *value = 1;
    return 1;
}

int r86_folder_supported(const char *name)
{
    return !strcmp(name, "SHGetFolderPathW") || !strcmp(name, "SHGetSpecialFolderPathW") ||
           !strcmp(name, "SHGetFileInfoW") || !strcmp(name, "Shell_NotifyIconW") ||
           !strcmp(name, "SHAddToRecentDocs");
}

static int finish(R86PlatformBridge *b, int special, uint32_t err, uint32_t *value)
{
    if (err) b->last_error = err;
    *value = special ? (uint32_t)!err : err ? UINT32_C(0x80070000) | err : 0;
    return 1;
}

static int remove_notification(R86Process *p, const uint8_t *args, uint32_t *value)
{
    if (pe_u32(args) != 2) return 0; /* NIM_DELETE */
    uint32_t address = pe_u32(args + 4);
    const uint8_t *data = r86_process_span(p, address, 12, 0);
    if (!data) { *value = address; return -1; }
    uint32_t size = pe_u32(data);
    if (size >= 12 && size <= 1024 && !r86_process_span(p, address, size, 0)) {
        *value = address;
        return -1;
    }
    *value = 0; /* No icon is registered on the host on the guest's behalf. */
    return 1;
}

int r86_folder_dispatch(R86PlatformBridge *b, const char *name, uint32_t args_va,
                        uint32_t *argc, uint32_t *value)
{
    if (!r86_folder_supported(name)) return 0;
    int special = !strcmp(name, "SHGetSpecialFolderPathW");
    int notify = !strcmp(name, "Shell_NotifyIconW");
    int recent = !strcmp(name, "SHAddToRecentDocs");
    unsigned words = notify || recent ? 2u : special ? 4u : 5u;
    const uint8_t *args = r86_process_span(b->process, args_va, 4 * words, 0);
    if (*argc < words || !args) { *value = args_va; return -1; }
    *argc = words;
    if (recent) { *value = 0; return 1; } /* Guest activity stays out of the host shell history. */
    if (notify) return remove_notification(b->process, args, value);
    if (!strcmp(name, "SHGetFileInfoW")) return display_name(b, args, value);
    uint32_t out_va = pe_u32(args + (special ? 4 : 16));
    uint32_t csidl = pe_u32(args + (special ? 8 : 4));
    uint32_t option = pe_u32(args + 12);
    uint32_t token = special ? 0 : pe_u32(args + 8);
    if (!out_va) return finish(b, special, INVALID_ARG, value);
    /* Both Win32 routines require a MAX_PATH WCHAR output buffer. Validate
     * before checking or creating folders, including an ordinary error path. */
    uint8_t *out = r86_process_span(b->process, out_va, 2 * R86_PATH_UNITS, 1);
    if (!out) { *value = out_va; return -1; }
    out[0] = out[1] = 0;
    const char *folder = folder_name(csidl & 0xffu);
    if (!folder || token || (!special && option > 1) || (csidl & ~(uint32_t)(CREATE | DONT_VERIFY | 0xff)))
        return finish(b, special, INVALID_ARG, value);
    if (special && option) csidl |= CREATE;
    uint32_t err = resolve(folder, csidl);
    if (!err) put_path(out, folder);
    return finish(b, special, err, value);
}
