/* perf_bench.c - measured polling vs interrupt performance for the SDK.
 *
 * The harness measures batches: one work item is "submit N loopback frames and
 * drain N RX frames". In IRQ mode the pending ICR is serviced as soon as the
 * coalescer fires, so packet/timer thresholds change the callback rate instead
 * of being bypassed by one forced interrupt per batch. All timings come from a
 * monotonic clock; no estimate or generated number is emitted.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ethsdk.h"
#include "ethsim.h"
#include "hw_offload.h"
#include "perf_stats.h"
#include "perf_timer.h"
#include "sdk_debug.h"

#define MAX_FRAME 2048u

typedef enum {
    MODE_POLL = 0,
    MODE_IRQ = 1
} bench_mode;

typedef struct {
    ethsdk_device *dev;
    uint32_t queues;
    uint32_t received;
    uint32_t callbacks;
} irq_ctx;

static void usage(const char *name)
{
    fprintf(stderr,
            "Usage: %s [options]\n"
            "  --mode poll|irq       data path under test (default poll)\n"
            "  --frames N            measured frames, divisible by --batch\n"
            "  --batch N             frames per timed batch\n"
            "  --warmup N            untimed batches before measurement\n"
            "  --ring N              TX/RX ring entries, power of two\n"
            "  --size N              frame size in bytes (46..2048)\n"
            "  --coalesce-pkts N     interrupt packet threshold\n"
            "  --coalesce-us N       interrupt timer budget\n"
            "  --queues N            RX queues for RSS (1..4)\n"
            "  --json                emit one JSON line for the Python harness\n",
            name);
}

static int parse_u32(const char *text, uint32_t *out)
{
    char *end = NULL;
    unsigned long value;

    if (text == NULL || *text == '\0') {
        return -1;
    }
    value = strtoul(text, &end, 10);
    if (end == NULL || *end != '\0' || value > 0xFFFFFFFFu) {
        return -1;
    }
    *out = (uint32_t)value;
    return 0;
}

static int is_power_of_two(uint32_t value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

static void build_frame(uint8_t *frame, uint32_t size, uint32_t seq)
{
    uint32_t i;

    memset(frame, 0, size);
    for (i = 0u; i < 6u; ++i) {
        frame[i] = (uint8_t)(0x02u + i);
        frame[6u + i] = (uint8_t)(0x20u + i);
    }
    frame[12] = 0x08u; /* IPv4 */
    frame[13] = 0x00u;
    frame[14] = 0x45u;
    ethsim_write_be16(frame + 16, (uint16_t)(size - 14u));
    frame[23] = 17u; /* UDP */
    frame[26] = 192u; frame[27] = 168u; frame[28] = 0u; frame[29] = 1u;
    frame[30] = 192u; frame[31] = 168u; frame[32] = 0u; frame[33] = 2u;
    /* Vary the source port so the RSS sweep exercises several flow hashes. */
    ethsim_write_be16(frame + 34, (uint16_t)(1234u + (seq % 997u)));
    ethsim_write_be16(frame + 36, 4321u);
    ethsim_write_be16(frame + 38, (uint16_t)(size - 42u));
    for (i = 42u; i < size; ++i) {
        frame[i] = (uint8_t)(i + seq);
    }
}

static void drain_irq(void *user, uint32_t mask)
{
    irq_ctx *ctx = (irq_ctx *)user;
    uint8_t rx[MAX_FRAME];
    uint32_t queue;
    uint32_t len;

    (void)mask;
    ++ctx->callbacks;
    for (queue = 0u; queue < ctx->queues; ++queue) {
        while (ethsdk_rx_poll(ctx->dev, queue, rx, sizeof(rx), &len, NULL) > 0) {
            ++ctx->received;
        }
    }
}

static int run_poll_batch(ethsdk_device *dev, const uint8_t *tx, uint32_t size,
                          uint32_t batch, uint32_t queues, uint32_t seq)
{
    uint8_t rx[MAX_FRAME];

    (void)seq; /* frame construction already happened in the caller */
    uint32_t received = 0u;
    uint32_t spins = 0u;
    uint32_t queue;
    uint32_t i;

    for (i = 0u; i < batch; ++i) {
        if (ethsdk_tx(dev, tx, size) != ETHSDK_OK) {
            return -1;
        }
    }
    while (received < batch && spins++ < batch * queues * 8u) {
        for (queue = 0u; queue < queues; ++queue) {
            while (ethsdk_rx_poll(dev, queue, rx, sizeof(rx), NULL, NULL) > 0) {
                ++received;
            }
        }
    }
    return received == batch ? 0 : -1;
}

/* Service every latched ICR bit. The spin bound also keeps the injected
 * missing-ack bug from turning the buggy CTest into an infinite loop. */
static int service_pending_irq(ethsdk_device *dev)
{
    ethsim_device *hw = ethsdk_debug_hw(dev);
    uint32_t spins = 0u;

    while (hw != NULL && ethsim_irq_pending(hw) != 0u && spins++ < 16u) {
        if (ethsdk_irq_handler(dev) != ETHSDK_OK) {
            return -1;
        }
    }
    return spins < 16u ? 0 : -1;
}

static int run_irq_batch(ethsdk_device *dev, const uint8_t *tx, uint32_t size,
                         uint32_t batch, irq_ctx *ctx, uint32_t seq,
                         uint32_t coalesce_us, uint64_t *sim_us)
{
    uint32_t i;

    (void)seq; /* frame construction already happened in the caller */
    for (i = 0u; i < batch; ++i) {
        if (ethsdk_tx(dev, tx, size) != ETHSDK_OK ||
            service_pending_irq(dev) != 0u) {
            return -1;
        }
    }
    /* Events still inside the moderation window are flushed by advancing
     * simulated device time; no wall-clock sleep is involved. */
    *sim_us += (uint64_t)coalesce_us + 1u;
    if (ethsdk_tick(dev, *sim_us) != ETHSDK_OK ||
        service_pending_irq(dev) != 0u) {
        return -1;
    }
    return ctx->received == batch ? 0 : -1;
}

int main(int argc, char **argv)
{
    static uint8_t tx[MAX_FRAME];
    bench_mode mode = MODE_POLL;
    uint32_t frames = 4096u;
    uint32_t batch = 64u;
    uint32_t warmup = 2u;
    uint32_t ring = 64u;
    uint32_t size = 64u;
    uint32_t coalesce_pkts = 1u;
    uint32_t coalesce_us = 0u;
    uint32_t queues = 1u;
    uint32_t batches;
    uint32_t i;
    int json = 0;
    int arg;
    ethsdk_device *dev = NULL;
    ethsdk_config cfg;
    ethsdk_stats stats;
    ethsdk_stats baseline;
    uint32_t irq_baseline = 0u;
    irq_ctx ctx;
    uint64_t *samples = NULL;
    perf_summary summary;
    uint64_t sim_us = 0u; /* monotonically increasing simulated device time */
    double elapsed_seconds;
    double pps;
    double mbps;

    for (arg = 1; arg < argc; ++arg) {
        if (strcmp(argv[arg], "--mode") == 0 && arg + 1 < argc) {
            ++arg;
            if (strcmp(argv[arg], "poll") == 0) {
                mode = MODE_POLL;
            } else if (strcmp(argv[arg], "irq") == 0) {
                mode = MODE_IRQ;
            } else {
                usage(argv[0]);
                return 2;
            }
        } else if (strcmp(argv[arg], "--frames") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &frames) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--batch") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &batch) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--warmup") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &warmup) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--ring") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &ring) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--size") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &size) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--coalesce-pkts") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &coalesce_pkts) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--coalesce-us") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &coalesce_us) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--queues") == 0 && arg + 1 < argc) {
            if (parse_u32(argv[++arg], &queues) != 0) { usage(argv[0]); return 2; }
        } else if (strcmp(argv[arg], "--json") == 0) {
            json = 1;
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    if (batch == 0u || frames < batch || frames % batch != 0u ||
        ring == 0u || !is_power_of_two(ring) || ring > 64u ||
        batch > ring || size < 46u || size > MAX_FRAME ||
        queues == 0u || queues > 4u || coalesce_pkts == 0u ||
        coalesce_pkts > 0xFFFFu || coalesce_us > 0xFFFFu) {
        fprintf(stderr, "perf_bench: invalid configuration\n");
        usage(argv[0]);
        return 2;
    }
    batches = frames / batch;

    if (ethsdk_default_config(&cfg) != ETHSDK_OK) {
        return 1;
    }
    cfg.loopback = 1u;
    cfg.tx_ring_entries = ring;
    cfg.rx_ring_entries = ring;
    cfg.buffer_size = MAX_FRAME;
    cfg.rx_queues = queues;
    cfg.coalesce_pkts = coalesce_pkts;
    cfg.coalesce_us = coalesce_us;
    if (ethsdk_init(&dev, &cfg) != ETHSDK_OK || dev == NULL) {
        fprintf(stderr, "perf_bench: ethsdk_init failed\n");
        return 1;
    }

    memset(&ctx, 0, sizeof(ctx));
    ctx.dev = dev;
    ctx.queues = queues;
    if (ethsdk_set_irq_callback(dev, drain_irq, &ctx) != ETHSDK_OK) {
        ethsdk_shutdown(dev);
        return 1;
    }

    samples = (uint64_t *)malloc((size_t)batches * sizeof(*samples));
    if (samples == NULL) {
        ethsdk_shutdown(dev);
        return 1;
    }

    /* Untimed warm-up: prime caches and branch predictors, and let the PHY
     * state machine settle before the first recorded batch. */
    for (i = 0u; i < warmup; ++i) {
        ctx.received = 0u;
        build_frame(tx, size, i * batch);
        if (mode == MODE_POLL) {
            if (run_poll_batch(dev, tx, size, batch, queues, i * batch) != 0) {
                fprintf(stderr, "perf_bench: warm-up poll batch %u failed\n", i);
                free(samples);
                ethsdk_shutdown(dev);
                return 1;
            }
        } else {
            if (run_irq_batch(dev, tx, size, batch, &ctx, i * batch,
                              coalesce_us, &sim_us) != 0) {
                fprintf(stderr, "perf_bench: warm-up IRQ batch %u failed\n", i);
                free(samples);
                ethsdk_shutdown(dev);
                return 1;
            }
        }
    }

    /* Counters below describe the measured window only; warm-up frames are
     * excluded so tx_packets/rx_packets match `frames` exactly. */
    if (ethsdk_get_stats(dev, &baseline) != ETHSDK_OK) {
        fprintf(stderr, "perf_bench: baseline stats failed\n");
        free(samples);
        ethsdk_shutdown(dev);
        return 1;
    }
    irq_baseline = ctx.callbacks;

    memset(&summary, 0, sizeof(summary));
    for (i = 0u; i < batches; ++i) {
        const uint64_t start = perf_now_ns();
        uint64_t end;
        int result;

        ctx.received = 0u;
        build_frame(tx, size, (warmup + i) * batch);
        if (mode == MODE_POLL) {
            result = run_poll_batch(dev, tx, size, batch, queues,
                                    (warmup + i) * batch);
        } else {
            result = run_irq_batch(dev, tx, size, batch, &ctx,
                                   (warmup + i) * batch, coalesce_us, &sim_us);
        }
        end = perf_now_ns();
        if (result != 0) {
            fprintf(stderr, "perf_bench: measured batch %u failed\n", i);
            free(samples);
            ethsdk_shutdown(dev);
            return 1;
        }
        samples[i] = end > start ? end - start : 0u;
    }

    perf_summarize(samples, (size_t)batches, &summary);
    if (ethsdk_get_stats(dev, &stats) != ETHSDK_OK) {
        free(samples);
        ethsdk_shutdown(dev);
        return 1;
    }
    stats.tx_packets -= baseline.tx_packets;
    stats.tx_bytes -= baseline.tx_bytes;
    stats.rx_packets -= baseline.rx_packets;
    stats.rx_bytes -= baseline.rx_bytes;
    stats.tx_errors -= baseline.tx_errors;
    stats.rx_errors -= baseline.rx_errors;
    stats.irq_count -= baseline.irq_count;
    stats.irq_coalesced -= baseline.irq_coalesced;
    stats.rx_dropped -= baseline.rx_dropped;

    elapsed_seconds = (double)summary.total_ns / 1000000000.0;
    pps = elapsed_seconds > 0.0 ? (double)frames / elapsed_seconds : 0.0;
    mbps = elapsed_seconds > 0.0
        ? (double)frames * (double)size * 8.0 / elapsed_seconds / 1000000.0
        : 0.0;

    if (json) {
        printf("{\"tool\":\"perf_bench\",\"mode\":\"%s\","
               "\"frames\":%" PRIu32 ",\"batch\":%" PRIu32 ","
               "\"batches\":%" PRIu32 ",\"warmup\":%" PRIu32 ","
               "\"ring_entries\":%" PRIu32 ",\"frame_size\":%" PRIu32 ","
               "\"coalesce_pkts\":%" PRIu32 ",\"coalesce_us\":%" PRIu32 ","
               "\"queues\":%" PRIu32 ",\"elapsed_ns\":%" PRIu64 ","
               "\"pps\":%.3f,\"mbps\":%.3f,"
               "\"p50_ns\":%" PRIu64 ",\"p99_ns\":%" PRIu64 ","
               "\"min_ns\":%" PRIu64 ",\"max_ns\":%" PRIu64 ","
               "\"tx_packets\":%" PRIu64 ",\"rx_packets\":%" PRIu64 ","
               "\"irq_callbacks\":%" PRIu32 ",\"irq_count\":%" PRIu64 ","
               "\"irq_coalesced\":%" PRIu64 ",\"tx_errors\":%" PRIu64 ","
               "\"rx_errors\":%" PRIu64 ",\"rx_dropped\":%" PRIu64 "}\n",
               mode == MODE_POLL ? "poll" : "irq",
               frames, batch, batches, warmup, ring, size,
               coalesce_pkts, coalesce_us, queues, summary.total_ns,
               pps, mbps, summary.p50_ns, summary.p99_ns,
               summary.min_ns, summary.max_ns, stats.tx_packets,
               stats.rx_packets, ctx.callbacks - irq_baseline,
               stats.irq_count, stats.irq_coalesced, stats.tx_errors,
               stats.rx_errors, stats.rx_dropped);
    } else {
        printf("perf_bench: mode=%s frames=%" PRIu32 " batch=%" PRIu32
               " ring=%" PRIu32 " queues=%" PRIu32
               " coalesce=%" PRIu32 "pkts/%" PRIu32 "us\n",
               mode == MODE_POLL ? "poll" : "irq", frames, batch, ring,
               queues, coalesce_pkts, coalesce_us);
        printf("perf_bench: pps=%.0f mbps=%.2f p50_ns=%" PRIu64
               " p99_ns=%" PRIu64 " elapsed_ns=%" PRIu64 "\n",
               pps, mbps, summary.p50_ns, summary.p99_ns, summary.total_ns);
    }

    free(samples);
    ethsdk_shutdown(dev);
    return 0;
}
