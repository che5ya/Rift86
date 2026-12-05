#ifndef RIFT86_PE_BYTES_H
#define RIFT86_PE_BYTES_H

#include <stdint.h>

/* Little-endian reads from a validated PE byte range, including unaligned fields. */
static inline uint16_t pe_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t pe_u32(const uint8_t *p)
{
    return pe_u16(p) | ((uint32_t)pe_u16(p + 2) << 16);
}

#endif
