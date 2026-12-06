#include "process_text_unicode.h"
#include "pe_bytes.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
/* The headless backend provides the deterministic tests used to recognize
 * byte-order marks and zero-extended ASCII. Windows supplies its own heuristics. */
static unsigned detect(const uint8_t *data, unsigned size)
{
    unsigned flags = size & 1 ? 0x0200 : 0, le_ascii = 0, be_ascii = 0;
    if (size >= 2) {
        unsigned signature = pe_u16(data);
        if (signature == 0xfeff) flags |= 8;
        if (signature == 0xfffe) flags |= 0x80;
    }
    for (unsigned i = 0; i + 1 < size; i += 2) {
        unsigned lo = data[i], hi = data[i + 1];
        if (!lo || !hi) flags |= 0x1000;
        le_ascii += !hi && lo && lo <= 127;
        be_ascii += !lo && hi && hi <= 127;
    }
    if (le_ascii && le_ascii == size / 2) flags |= 1;
    if (be_ascii && be_ascii == size / 2) flags |= 0x10;
    return flags;
}
#endif

int r86_text_unicode(R86Process *p, uint32_t va, uint32_t *argc, uint32_t *value)
{
    const uint8_t *args = r86_process_span(p, va, 12, 0);
    if (*argc < 3 || !args) { *value = va; return -1; }
    *argc = 3;
    uint32_t source = pe_u32(args), bytes = pe_u32(args + 4), test = pe_u32(args + 8);
    *value = 0;
    if (!source || !bytes || bytes > INT32_MAX) return 1;
    const uint8_t *data = r86_process_span(p, source, bytes, 0);
    if (!data) { *value = source; return -1; }
    uint8_t *flags = test ? r86_process_span(p, test, 4, 1) : NULL;
    if (test && !flags) { *value = test; return -1; }
    int bits = flags ? (int32_t)pe_u32(flags) : 0xffff;
#ifdef _WIN32
    *value = IsTextUnicode(data, (int)bytes, flags ? &bits : NULL) != 0;
#else
    bits &= (int)detect(data, bytes);
    *value = (bits & 15) && !(bits & 0xff0);
#endif
    if (flags) r86_put_u32(flags, (uint32_t)bits);
    return 1;
}
