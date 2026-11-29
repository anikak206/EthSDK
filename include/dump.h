/* dump.h - human-readable register, ring and state dumps for support bundles.
 *
 * These functions only read state; they never poke hardware or clear a latch.
 * They are intentionally in a separate library so production SDK users do not
 * pay for them unless a debug tool links it.
 */
#ifndef ETHSDK_DUMP_H
#define ETHSDK_DUMP_H

#include <stdio.h>
#include "ethsim.h"

void ethsim_dump_regs(const ethsim_device *dev, FILE *out);
void ethsim_dump_ring(const ethsim_device *dev, int tx, uint32_t queue,
                      FILE *out);
void ethsim_dump_state(const ethsim_device *dev, FILE *out);

#endif /* ETHSDK_DUMP_H */
