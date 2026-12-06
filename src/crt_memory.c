#include "crt_internal.h"

#include <stdlib.h>
#include <string.h>

const uint8_t *r86_crt_text(R86CrtCall *call, uint32_t va, unsigned width, size_t *size)
{
    const R86PeImage *image = call->bridge->image;
    const uint8_t *start = r86_process_span(call->bridge->process, va, width, 0);
    if (!start) {
        r86_crt_fault(call, va);
        return NULL;
    }
    size_t available = image->size - (va - image->base);
    if (width == 1) {
        const uint8_t *end = memchr(start, 0, available);
        if (end) {
            *size = (size_t)(end - start);
            return start;
        }
    } else {
        for (size_t i = 0; i + 2 <= available; i += 2) {
            if (!pe_u16(start + i)) {
                *size = i;
                return start;
            }
        }
    }
    r86_crt_fault(call, va + (uint32_t)(available - available % width));
    return NULL;
}

static int compare_text(R86CrtCall *call, unsigned width)
{
    uint32_t left = call->args[0], right = call->args[1];
    uint32_t remaining = call->op == CRT_STRNCMP ? call->args[2] : UINT32_MAX;
    while (remaining--) {
        const uint8_t *a = r86_process_span(call->bridge->process, left, width, 0);
        const uint8_t *b = r86_process_span(call->bridge->process, right, width, 0);
        if (!a || !b)
            return r86_crt_fault(call, !a ? left : right);
        int x = width == 2 ? pe_u16(a) : *a;
        int y = width == 2 ? pe_u16(b) : *b;
        if (x != y || !x) {
            *call->value = (uint32_t)(x - y);
            return 1;
        }
        left += width;
        right += width;
    }
    *call->value = 0;
    return 1;
}

/* strncpy and strncat may read a counted prefix without a terminating NUL. */
static const uint8_t *prefix_text(R86CrtCall *call, uint32_t va, size_t limit, size_t *length)
{
    const uint8_t *src = r86_process_span(call->bridge->process, va, 1, 0);
    if (!src) { r86_crt_fault(call, va); return NULL; }
    const R86PeImage *image = call->bridge->image;
    size_t available = image->size - (va - image->base);
    size_t count = available < limit ? available : limit;
    const uint8_t *end = memchr(src, 0, count);
    if (!end && count < limit) { r86_crt_fault(call, va + (uint32_t)count); return NULL; }
    *length = end ? (size_t)(end - src) : count;
    return src;
}

static int copy_narrow(R86CrtCall *call)
{
    uint32_t dest = call->args[0], count = call->args[2];
    size_t begin = 0, length;
    *call->value = dest;
    if (call->op != CRT_STRCPY && !count) return 1;
    if (call->op == CRT_STRNCAT && !r86_crt_text(call, dest, 1, &begin)) return -1;
    const uint8_t *src = call->op == CRT_STRCPY ? r86_crt_text(call, call->args[1], 1, &length)
                                                : prefix_text(call, call->args[1], count, &length);
    if (!src) return -1;
    size_t bytes = call->op == CRT_STRNCPY ? count : length + 1;
    uint32_t at = dest + (uint32_t)begin;
    uint8_t *out = r86_process_span(call->bridge->process, at, bytes, 1);
    if (!out) return r86_crt_fault(call, at);
    memmove(out, src, length);
    memset(out + length, 0, bytes - length);
    return 1;
}

static int search_narrow(R86CrtCall *call)
{
    size_t length;
    const uint8_t *text = r86_crt_text(call, call->args[0], 1, &length);
    if (!text) return -1;
    const uint8_t *match;
    if (call->op == CRT_STRCHR) {
        match = memchr(text, (unsigned char)call->args[1], length + 1);
    } else {
        size_t needle_bytes;
        const uint8_t *needle = r86_crt_text(call, call->args[1], 1, &needle_bytes);
        if (!needle) return -1;
        match = (const uint8_t *)strstr((const char *)text, (const char *)needle);
    }
    *call->value = match ? call->args[0] + (uint32_t)(match - text) : 0;
    return 1;
}

/* Use code-unit indices to compare guest UTF-16 independently of host wchar_t. */
static uint32_t match_prefix(const uint8_t *needle, const uint32_t *prefix,
                             uint32_t length, uint16_t unit)
{
    while (length && pe_u16(needle + 2 * length) != unit)
        length = prefix[length - 1];
    return length + (pe_u16(needle + 2 * length) == unit);
}

static int find_wide(R86CrtCall *call)
{
    size_t bytes, pattern_bytes;
    const uint8_t *pattern = r86_crt_text(call, call->args[1], 2, &pattern_bytes);
    if (!pattern)
        return -1;
    if (!pattern_bytes) {
        *call->value = call->args[0];
        return 1;
    }
    const uint8_t *text = r86_crt_text(call, call->args[0], 2, &bytes);
    if (!text)
        return -1;
    if (pattern_bytes > bytes)
        return 1;
    uint32_t units = (uint32_t)(pattern_bytes / 2);
    uint32_t *prefix = calloc(units, sizeof *prefix);
    if (!prefix)
        return 0; /* The host cannot complete this lookup. */
    for (uint32_t i = 1; i < units; ++i)
        prefix[i] = match_prefix(pattern, prefix, prefix[i - 1], pe_u16(pattern + 2*i));
    uint32_t matched = 0;
    for (size_t i = 0; i < bytes; i += 2) {
        matched = match_prefix(pattern, prefix, matched, pe_u16(text + i));
        if (matched == units) {
            *call->value = call->args[0] + (uint32_t)(i + 2 - pattern_bytes);
            break;
        }
    }
    free(prefix);
    return 1;
}

static int byte_operation(R86CrtCall *call)
{
    uint32_t first = call->args[0], second = call->args[1], size = call->args[2];
    *call->value = call->op == CRT_MEMCMP ? 0 : first;
    if (!size)
        return 1;
    uint8_t *a = r86_process_span(call->bridge->process, first, size, call->op != CRT_MEMCMP);
    if (!a)
        return r86_crt_fault(call, first);
    if (call->op == CRT_MEMSET) {
        memset(a, (uint8_t)second, size);
        return 1;
    }
    const uint8_t *b = r86_process_span(call->bridge->process, second, size, 0);
    if (!b)
        return r86_crt_fault(call, second);
    if (call->op == CRT_MEMCMP)
        *call->value = (uint32_t)memcmp(a, b, size);
    else
        memmove(a, b, size);
    return 1;
}

/* The initial MSVCRT "C" locale is independent of the host locale. Keep EOF
 * and other out-of-domain ints distinct from any byte with the same low bits. */
static uint32_t classify_byte(R86CrtOperation op, uint32_t c)
{
    enum { UPPER=1, LOWER=2, DIGIT=4, SPACE=8, PUNCT=16, CONTROL=32 };
    static const unsigned masks[] = {
        UPPER|LOWER|DIGIT, UPPER|LOWER, DIGIT, UPPER, LOWER, PUNCT, SPACE, CONTROL
    };
    unsigned flags = 0;
    if (c >= 'A' && c <= 'Z') flags = UPPER;
    else if (c >= 'a' && c <= 'z') flags = LOWER;
    else if (c >= '0' && c <= '9') flags = DIGIT;
    else if (c > ' ' && c < 127) flags = PUNCT;
    else if (c < ' ' || c == 127) flags = CONTROL;
    if (c == ' ' || (c >= '\t' && c <= '\r')) flags |= SPACE;
    if (op == CRT_TOLOWER) return flags == UPPER ? c + ('a' - 'A') : c;
    if (op == CRT_TOUPPER) return flags == LOWER ? c - ('a' - 'A') : c;
    return flags & masks[op - CRT_ISALNUM];
}

int r86_crt_memory(R86CrtCall *call)
{
    R86Process *process = call->bridge->process;
    if (call->op >= CRT_ISALNUM && call->op <= CRT_TOUPPER) {
        *call->value = classify_byte(call->op, call->args[0]);
        return 1;
    }
    switch (call->op) {
    case CRT_ABS:
        /* MSVCRT preserves the bit pattern for INT_MIN on i386. */
        *call->value = (int32_t)call->args[0] < 0 ? 0u - call->args[0] : call->args[0];
        return 1;
    case CRT_MALLOC:
        *call->value = r86_process_alloc(process, call->args[0]);
        return 1;
    case CRT_REALLOC:
        *call->value = r86_process_realloc(process, call->args[0], call->args[1]);
        return 1;
    case CRT_FREE:
        return !call->args[0] || r86_process_free(process, call->args[0])
            ? 1 : r86_crt_fault(call, call->args[0]);
    case CRT_STRLEN: {
        size_t size;
        if (!r86_crt_text(call, call->args[0], 1, &size))
            return -1;
        *call->value = (uint32_t)size;
        return 1;
    }
    case CRT_STRCMP: case CRT_STRNCMP: return compare_text(call, 1);
    case CRT_STRCPY: case CRT_STRNCPY: case CRT_STRNCAT: return copy_narrow(call);
    case CRT_STRCHR: case CRT_STRSTR: return search_narrow(call);
    case CRT_WCSCMP: return compare_text(call, 2);
    case CRT_WCSSTR: return find_wide(call);
    default: return byte_operation(call);
    }
}
