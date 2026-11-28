/* l2_echo_poll.c - sample app (a): polling-mode L2 echo via SDK loopback.
 *
 * No interrupt, no kernel networking: submit a frame, poll the RX ring until
 * it comes back, and compare the bytes. This is the simplest integration a
 * customer can copy.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ethsdk.h"

#define MAX_FRAME 2048u /* ETHSIM_BUFFER_MAX */

static void usage(const char *name)
{
    fprintf(stderr, "Usage: %s [--frames N] [--size BYTES]\n", name);
}

static uint32_t build_frame(uint8_t *frame, uint32_t size, uint8_t seq)
{
    uint32_t i;

    memset(frame, 0, size);
    for (i = 0u; i < 6u; ++i) {
        frame[i] = (uint8_t)(0x02u + i);       /* destination MAC */
        frame[6u + i] = (uint8_t)(0x20u + i);  /* source MAC */
    }
    frame[12] = 0x88u; /* custom L2 EtherType */
    frame[13] = 0xB5u;
    frame[14] = seq;
    for (i = 15u; i < size; ++i) {
        frame[i] = (uint8_t)(i * 7u + seq);
    }
    return size;
}

int main(int argc, char **argv)
{
    uint32_t frames = 4u;
    uint32_t size = 64u;
    uint32_t seq;
    uint32_t spins;
    uint32_t len = 0u;
    uint8_t tx[MAX_FRAME];
    uint8_t rx[MAX_FRAME];
    ethsdk_device *dev = NULL;
    ethsdk_config cfg;
    uint32_t matched = 0u;
    int arg;

    for (arg = 1; arg < argc; ++arg) {
        if (strcmp(argv[arg], "--frames") == 0 && arg + 1 < argc) {
            frames = (uint32_t)strtoul(argv[++arg], NULL, 10);
        } else if (strcmp(argv[arg], "--size") == 0 && arg + 1 < argc) {
            size = (uint32_t)strtoul(argv[++arg], NULL, 10);
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (frames == 0u || size < 15u || size > sizeof(tx)) {
        usage(argv[0]);
        return 2;
    }

    if (ethsdk_default_config(&cfg) != ETHSDK_OK) {
        return 1;
    }
    cfg.loopback = 1u;
    if (ethsdk_init(&dev, &cfg) != ETHSDK_OK || dev == NULL) {
        fprintf(stderr, "ethsdk_init failed\n");
        return 1;
    }

    for (seq = 0u; seq < frames; ++seq) {
        build_frame(tx, size, (uint8_t)seq);
        if (ethsdk_tx(dev, tx, size) != ETHSDK_OK) {
            fprintf(stderr, "TX failed on frame %u\n", seq);
            break;
        }
        spins = 0u;
        while (spins++ < 1000u) {
            if (ethsdk_rx_poll(dev, 0u, rx, sizeof(rx), &len, NULL) > 0) {
                break;
            }
        }
        if (len == size && memcmp(tx, rx, size) == 0) {
            ++matched;
        } else {
            fprintf(stderr, "frame %u mismatch (rx_len=%u)\n", seq, len);
        }
    }

    printf("l2_echo_poll: frames=%u matched=%u size=%u\n", frames, matched, size);
    ethsdk_shutdown(dev);
    return matched == frames ? 0 : 1;
}
