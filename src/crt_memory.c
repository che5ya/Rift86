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
    for (;;) {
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

int r86_crt_memory(R86CrtCall *call)
{
    R86Process *process = call->bridge->process;
    switch (call->op) {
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
    case CRT_STRCMP: return compare_text(call, 1);
    case CRT_WCSCMP: return compare_text(call, 2);
    case CRT_WCSSTR: return find_wide(call);
    default: return byte_operation(call);
    }
}
