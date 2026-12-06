#include "crt_internal.h"
#include "win86_adapter.h"

typedef struct {
    R86CrtBridge *bridge;
    uint8_t *data;
    uint32_t base, width, proc;
} Sort;

static int compare(Sort *sort, uint32_t left, uint32_t right, int *order)
{
    const uint32_t args[] = {sort->base + left * sort->width, sort->base + right * sort->width};
    R86Win86Outcome result = r86_win86_cdecl_callback_args(sort->proc, args, 2);
    if (result.result.status != R86_RETURNED) {
        if (sort->bridge->callback_error.status == R86_RETURNED)
            sort->bridge->callback_error = result.result;
        return 0;
    }
    *order = (int32_t)result.cpu.eax;
    return 1;
}

static void exchange(Sort *sort, uint32_t left, uint32_t right)
{
    uint8_t *a = sort->data + (size_t)left * sort->width;
    uint8_t *b = sort->data + (size_t)right * sort->width;
    for (uint32_t i = 0; i < sort->width; ++i) {
        uint8_t tmp = a[i];
        a[i] = b[i];
        b[i] = tmp;
    }
}

/* Heap sort keeps every element at its guest address range and needs no
 * global comparator state, including during recursive guest imports. */
static int sift(Sort *sort, uint32_t root, uint32_t count)
{
    while (root < count / 2) {
        uint32_t child = root * 2 + 1;
        int order;
        if (child + 1 < count) {
            if (!compare(sort, child, child + 1, &order)) return 0;
            if (order < 0) ++child;
        }
        if (!compare(sort, root, child, &order)) return 0;
        if (order >= 0) break;
        exchange(sort, root, child);
        root = child;
    }
    return 1;
}

int r86_crt_sort(R86CrtCall *call)
{
    uint32_t base = call->args[0], count = call->args[1], width = call->args[2], proc = call->args[3];
    if (count < 2 || !width) return 1;
    if (count > UINT32_MAX / width) return r86_crt_fault(call, base);
    uint8_t *data = r86_process_span(call->bridge->process, base, count * width, 1);
    if (!data) return r86_crt_fault(call, base);
    Sort sort = {call->bridge, data, base, width, proc};
    for (uint32_t root = count / 2; root--;)
        if (!sift(&sort, root, count)) return 0;
    while (--count) {
        exchange(&sort, 0, count);
        if (!sift(&sort, 0, count)) return 0;
    }
    return 1;
}
