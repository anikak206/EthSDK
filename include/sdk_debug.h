/* sdk_debug.h - internal FAE-only accessor, NOT part of the stable SDK ABI.
 *
 * Customer code must not include this header. Debug tools use it to dump the
 * simulated MMIO window and rings behind an opaque ethsdk_device handle.
 */
#ifndef ETHSDK_SDK_DEBUG_H
#define ETHSDK_SDK_DEBUG_H

#include "ethsdk.h"
#include "ethsim.h"

ethsim_device *ethsdk_debug_hw(const ethsdk_device *dev);

#endif /* ETHSDK_SDK_DEBUG_H */
