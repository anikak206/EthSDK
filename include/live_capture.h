/* live_capture.h - AF_PACKET raw-socket capture (Linux, root required).
 *
 * The API exists on every platform so tools compile everywhere; on non-Linux
 * systems live_capture_run() simply returns an error.
 */
#ifndef ETHSDK_LIVE_CAPTURE_H
#define ETHSDK_LIVE_CAPTURE_H

#include <stddef.h>
#include <stdint.h>

typedef void (*packet_callback)(const uint8_t *frame, size_t len, void *ctx);

int live_capture_available(void);
/* max_packets == 0 means "until interrupted". Returns 0 on clean stop. */
int live_capture_run(const char *iface, unsigned max_packets,
                     packet_callback callback, void *ctx);

#endif /* ETHSDK_LIVE_CAPTURE_H */
