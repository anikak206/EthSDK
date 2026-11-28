/* irq_counter.c - sample app (b): interrupt-driven packet counter.
 *
 * Frames are transmitted in loopback; the SDK IRQ callback drains the RX ring
 * and counts packets. Coalescing is configurable from the command line so the
 * same binary can demonstrate the performance trade-off in Part 5.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ethsdk.h"

#define MAX_FRAME 2048u

typedef struct {
    ethsdk_device *dev;
    uint32_t packets;
    uint32_t irq_callbacks;
    uint32_t bad_frames;
} counter_ctx;

static void usage(const char *name)
{
    fprintf(stderr,
            "Usage: %s [--frames N] [--coalesce-pkts N] [--coalesce-us N]\n",
            name);
}

static void on_irq(void *user, uint32_t mask)
{
    counter_ctx *ctx = (counter_ctx *)user;
    uint8_t frame[MAX_FRAME];
    uint32_t len = 0u;

    (void)mask;
    ++ctx->irq_callbacks;
    while (ethsdk_rx_poll(ctx->dev, 0u, frame, sizeof(frame), &len, NULL) > 0) {
        if (len == 46u && frame[14] == 0x45u) {
            ++ctx->packets;
        } else {
            ++ctx->bad_frames;
        }
    }
}

int main(int argc, char **argv)
{
    uint32_t frames = 6u;
    uint32_t coalesce_pkts = 2u;
    uint32_t coalesce_us = 1000u;
    uint32_t i;
    uint8_t frame[46];
    counter_ctx ctx;
    ethsdk_device *dev = NULL;
    ethsdk_config cfg;
    ethsdk_stats stats;

    for (int arg = 1; arg < argc; ++arg) {
        if (strcmp(argv[arg], "--frames") == 0 && arg + 1 < argc) {
            frames = (uint32_t)strtoul(argv[++arg], NULL, 10);
        } else if (strcmp(argv[arg], "--coalesce-pkts") == 0 && arg + 1 < argc) {
            coalesce_pkts = (uint32_t)strtoul(argv[++arg], NULL, 10);
        } else if (strcmp(argv[arg], "--coalesce-us") == 0 && arg + 1 < argc) {
            coalesce_us = (uint32_t)strtoul(argv[++arg], NULL, 10);
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (frames == 0u || coalesce_pkts == 0u) {
        usage(argv[0]);
        return 2;
    }

    if (ethsdk_default_config(&cfg) != ETHSDK_OK) {
        return 1;
    }
    cfg.loopback = 1u;
    cfg.coalesce_pkts = coalesce_pkts;
    cfg.coalesce_us = coalesce_us;
    if (ethsdk_init(&dev, &cfg) != ETHSDK_OK || dev == NULL) {
        fprintf(stderr, "ethsdk_init failed\n");
        return 1;
    }

    memset(&ctx, 0, sizeof(ctx));
    ctx.dev = dev;
    if (ethsdk_set_irq_callback(dev, on_irq, &ctx) != ETHSDK_OK) {
        ethsdk_shutdown(dev);
        return 1;
    }

    for (i = 0u; i < frames; ++i) {
        memset(frame, 0, sizeof(frame));
        frame[12] = 0x08u; /* IPv4 */
        frame[13] = 0x00u;
        frame[14] = 0x45u;
        if (ethsdk_tx(dev, frame, (uint32_t)sizeof(frame)) != ETHSDK_OK) {
            fprintf(stderr, "TX failed on frame %u\n", i);
            break;
        }
        (void)ethsdk_tick(dev, i * 10u);
        (void)ethsdk_irq_handler(dev);
    }

    /* Flush any events still inside the coalescing window. */
    (void)ethsdk_tick(dev, 100000u);
    (void)ethsdk_irq_handler(dev);

    if (ethsdk_get_stats(dev, &stats) != ETHSDK_OK) {
        ethsdk_shutdown(dev);
        return 1;
    }
    printf("irq_counter: frames=%u rx=%u bad=%u irq_callbacks=%u "
           "irq_count=%llu coalesced=%llu\n",
           frames, ctx.packets, ctx.bad_frames, ctx.irq_callbacks,
           (unsigned long long)stats.irq_count,
           (unsigned long long)stats.irq_coalesced);

    ethsdk_shutdown(dev);
    return ctx.packets == frames && ctx.bad_frames == 0u ? 0 : 1;
}
