/* Intel SDM Vol. 1, x87 environment, and Vol. 2, FNCLEX, FNINIT and FLDCW. */
#include "rift86_internal.h"

enum { RESET_CONTROL = 0x037f, CONTROL_BITS = 0x1f3f, CONTROL_BIT6 = 0x40,
       EXCEPTION_FLAGS = 0x003f, EXCEPTION_SUMMARY = 0x0080, BUSY = 0x8000 };

static void load_control(R86X87 *x87, uint16_t value)
{
    x87->control = (value & CONTROL_BITS) | CONTROL_BIT6;
    x87->status &= ~(EXCEPTION_SUMMARY | BUSY);
    if (x87->status & EXCEPTION_FLAGS & ~x87->control)
        x87->status |= EXCEPTION_SUMMARY | BUSY;
}

R86Status r86_x87_step(const Machine *m, R86Context *cpu, const Instruction *ins,
                       Operation op, uint32_t *fault)
{
    R86X87 *x87 = m->binding.x87 ? m->binding.x87 : &cpu->x87;
    if ((op == X87_WAIT || op == X87_LOAD_CONTROL) && (x87->status & EXCEPTION_SUMMARY))
        return R86_X87_ERROR;
    uint32_t value;
    switch (op) {
    case X87_WAIT: return R86_RETURNED;
    case X87_CLEAR:
        x87->status &= ~UINT16_C(0x80ff); /* Exception flags, stack fault, summary and busy. */
        return R86_RETURNED;
    case X87_INIT:
        *x87 = (R86X87){.control=RESET_CONTROL};
        return R86_RETURNED;
    case X87_LOAD_CONTROL:
        if (!r86_read(m, cpu, ins->src, &value, fault)) return R86_MEMORY_FAULT;
        load_control(x87, (uint16_t)value);
        return R86_RETURNED;
    case X87_STORE_CONTROL:
        value = x87->control ? x87->control : RESET_CONTROL;
        break;
    case X87_STORE_STATUS:
        value = x87->status;
        break;
    default: return R86_UNSUPPORTED;
    }
    return r86_write(m, cpu, ins->dst, value, fault) ? R86_RETURNED : R86_MEMORY_FAULT;
}
