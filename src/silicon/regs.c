/* regs.c - bit-field helpers for the register file. */
#include "hw_regs.h"

uint32_t ethsim_field_shift(uint32_t mask)
{
    uint32_t shift = 0u;
    while ((mask & UINT32_C(1)) == 0u && mask != 0u) {
        mask >>= 1;
        ++shift;
    }
    return shift;
}

uint32_t ethsim_field_get(uint32_t value, uint32_t mask)
{
    return (value & mask) >> ethsim_field_shift(mask);
}

uint32_t ethsim_field_set(uint32_t value, uint32_t mask, uint32_t field)
{
    const uint32_t shift = ethsim_field_shift(mask);
    return (value & ~mask) | ((field << shift) & mask);
}
