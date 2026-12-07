/* PE Format, "Load Configuration Structure (Image Only)". Legacy linkers
 * advertise 64 bytes in the directory while the embedded Size includes SafeSEH
 * or guard metadata. Read the embedded extent only after checking file bounds. */
#include "pe_config.h"
#include "pe_bytes.h"
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <errno.h>
#include <sys/random.h>
#endif

static const R86PeRegion *region(const R86PeRegion *regions, unsigned count,
                                 uint32_t rva, uint32_t size)
{
    for (unsigned i = 0; i < count; ++i) {
        const R86PeRegion *r = regions + i;
        if (rva >= r->range.rva && size <= r->range.size &&
            rva - r->range.rva <= r->range.size - size) return r;
    }
    return NULL;
}

static int seed(uint32_t *cookie)
{
#ifdef _WIN32
    return BCryptGenRandom(NULL, (PUCHAR)cookie, sizeof *cookie,
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
#else
    ssize_t n;
    do n = getrandom(cookie, sizeof *cookie, 0); while (n < 0 && errno == EINTR);
    return n == (ssize_t)sizeof *cookie;
#endif
}

static R86PeStatus init_cookie(R86PeImage *image, uint32_t va,
                               const R86PeRegion *regions, unsigned count)
{
    if (!va) return R86_PE_OK;
    const R86PeRegion *r = region(regions, count, va - image->base, 4);
    if (va < image->base || !r || !r->writable || r->executable) return R86_PE_LOAD_CONFIG;
    uint8_t *dest = image->bytes + (va - image->base);
    uint32_t cookie = pe_u32(dest);
    if (cookie != UINT32_C(0xbb40e64e) && (cookie >> 16)) return R86_PE_OK;
    do {
        if (!seed(&cookie)) return R86_PE_COOKIE_FAILURE;
    } while (cookie == UINT32_C(0xbb40e64e) || !(cookie >> 16));
    for (unsigned i = 0; i < 4; ++i) dest[i] = (uint8_t)(cookie >> (8*i));
    return R86_PE_OK;
}

static int safe_handlers(const uint8_t *p, const R86PeRegion *regions, unsigned count,
                         const R86PeImage *image)
{
    uint32_t va = pe_u32(p), n = pe_u32(p + 4);
    if (!va || !n) return !va && !n;
    if (va < image->base || n > image->image_size / 4 ||
        !region(regions, count, va - image->base, n * 4)) return 0;
    const uint8_t *list = image->bytes + (va - image->base);
    uint32_t previous = 0;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t rva = pe_u32(list + i * 4);
        if (rva < image->code_rva || rva - image->code_rva >= image->code_size ||
            (i && rva <= previous)) return 0;
        previous = rva;
    }
    return 1;
}

/* PE32 check-only CFG can declare instrumentation without a function table.
 * An uninstrumented image can also contain an idle guard pointer. */
static int load_guard_slot(const uint8_t *fields, const R86PeRegion *regions, unsigned count,
                           R86PeImage *image)
{
    enum { CF_INSTRUMENTED = 0x100 };
    const uint8_t absent[12] = {0}; /* Dispatch pointer, function table and count. */
    uint32_t flags = pe_u32(fields + 16);
    if ((flags != 0 && flags != CF_INSTRUMENTED) || memcmp(fields + 4, absent, sizeof absent))
        return 0;
    uint32_t slot = pe_u32(fields);
    if (!slot) return !flags;
    if (slot < image->base || slot % 4) return 0;
    const R86PeRegion *section = region(regions, count, slot - image->base, 4);
    if (!section || (flags && (section->writable || section->executable))) return 0;
    uint32_t target = pe_u32(image->bytes + (slot - image->base));
    if (target < image->base + image->code_rva ||
        target - image->base - image->code_rva >= image->code_size) return 0;
    if (flags) image->cfg_slot = slot;
    return 1;
}

R86PeStatus r86_pe_load_config(R86PeRange config, const R86PeRegion *regions,
                               unsigned count, R86PeImage *image)
{
    if (!config.size) return R86_PE_OK;
    if (config.size != 64 && config.size != 72 && config.size != 92) return R86_PE_LOAD_CONFIG;
    const uint8_t *p = image->bytes + config.rva;
    uint32_t size = pe_u32(p);
    if ((size != 64 && size != 72 && size != 92) || size < config.size ||
        !region(regions, count, config.rva, size)) return R86_PE_LOAD_CONFIG;
    /* Global flags, critical-section timeout, heap, affinity and edit-list
     * settings are unsupported. Timestamp and version are descriptive only. */
    const uint8_t zero[48] = {0};
    if (memcmp(p + 12, zero, sizeof zero)) return R86_PE_LOAD_CONFIG;
    if (size >= 72 && !safe_handlers(p + 64, regions, count, image)) return R86_PE_LOAD_CONFIG;
    if (size == 92 && !load_guard_slot(p + 72, regions, count, image)) return R86_PE_LOAD_CONFIG;
    return init_cookie(image, pe_u32(p + 60), regions, count);
}
