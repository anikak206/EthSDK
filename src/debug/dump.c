/* dump.c - decode registers and descriptor rings without changing state. */
#include <string.h>
#include "dump.h"

static const char *const reg_names[ETH_REG_COUNT] = {
    "CTRL", "STATUS", "IMR", "ICR",
    "TDBA", "RDBA", "TDH", "TDT",
    "RDH", "RDT", "TXCKSUM", "VLAN",
    "RSS", "MDIO", "IRQ_CFG", "IRQ_STATE"
};

void ethsim_dump_regs(const ethsim_device *dev, FILE *out)
{
    /* ethsim_mmio_read is non-const because real MMIO reads can have side
     * effects; a dump only touches side-effect-free register offsets. */
    ethsim_device *mmio = (ethsim_device *)dev;
    uint32_t offset;

    if (dev == NULL || out == NULL) {
        return;
    }
    (void)fprintf(out, "== MMIO registers ==\n");
    for (offset = 0u; offset < ETH_REG_COUNT; ++offset) {
        const uint32_t value = ethsim_mmio_read(mmio, offset * 4u);
        (void)fprintf(out, "0x%02X %-10s = 0x%08X\n", offset * 4u,
                      reg_names[offset], value);
    }
    (void)fprintf(out,
                  "decode: CTRL[EN=%u TX=%u RX=%u RSS=%u LOOP=%u] "
                  "ICR=0x%X IMR=0x%X IRQ_CFG[us=%u pkts=%u] "
                  "armed=%u fired=%u coalesced=%llu\n",
                  (unsigned)((dev->regs[ETH_REG_CTRL >> 2] & ETH_CTRL_EN) != 0u),
                  (unsigned)((dev->regs[ETH_REG_CTRL >> 2] & ETH_CTRL_TX_EN) != 0u),
                  (unsigned)((dev->regs[ETH_REG_CTRL >> 2] & ETH_CTRL_RX_EN) != 0u),
                  (unsigned)((dev->regs[ETH_REG_CTRL >> 2] & ETH_CTRL_RSS_EN) != 0u),
                  (unsigned)((dev->regs[ETH_REG_CTRL >> 2] & ETH_CTRL_LOOPBACK) != 0u),
                  (unsigned)ethsim_irq_pending(dev),
                  (unsigned)dev->regs[ETH_REG_IMR >> 2],
                  (unsigned)dev->coalesce_us, (unsigned)dev->coalesce_pkts,
                  (unsigned)dev->armed_events, (unsigned)dev->irq_fired,
                  (unsigned long long)dev->irq_coalesced);
}

void ethsim_dump_ring(const ethsim_device *dev, int tx, uint32_t queue,
                      FILE *out)
{
    const ethsim_ring *ring;
    uint32_t i;

    if (dev == NULL || out == NULL) {
        return;
    }
    if (tx) {
        ring = &dev->tx_ring;
        (void)fprintf(out, "== TX ring ==\n");
    } else {
        if (queue >= ETHSIM_MAX_QUEUES) {
            return;
        }
        ring = &dev->rx_ring[queue];
        (void)fprintf(out, "== RX ring queue %u ==\n", (unsigned)queue);
    }
    if (ring->desc == NULL || ring->size == 0u) {
        (void)fprintf(out, "  (not initialised)\n");
        return;
    }
    (void)fprintf(out, "head=%u tail=%u size=%u buf_size=%u busy=%u\n",
                  (unsigned)ring->head, (unsigned)ring->tail,
                  (unsigned)ring->size, (unsigned)ring->buf_size,
                  tx ? ethsim_ring_tx_busy_count(ring) : 0u);
    for (i = 0u; i < ring->size; ++i) {
        const ethsim_desc *d = &ring->desc[i];
        (void)fprintf(out,
                      "  desc[%02u] addr=0x%08X len=%5u ctrl=0x%08X "
                      "OWN=%u EOP=%u status=0x%08X\n",
                      (unsigned)i, (unsigned)d->addr, (unsigned)d->len,
                      (unsigned)d->ctrl,
                      (unsigned)((d->ctrl & ETHSIM_DESC_OWN) != 0u),
                      (unsigned)((d->ctrl & ETHSIM_DESC_EOP) != 0u),
                      (unsigned)d->status);
    }
}

void ethsim_dump_state(const ethsim_device *dev, FILE *out)
{
    uint32_t queue;

    if (dev == NULL || out == NULL) {
        return;
    }
    ethsim_dump_regs(dev, out);
    ethsim_dump_ring(dev, 1, 0u, out);
    for (queue = 0u; queue < dev->queues; ++queue) {
        ethsim_dump_ring(dev, 0, queue, out);
    }
    (void)fprintf(out,
                  "== Statistics ==\n"
                  "tx_packets=%llu tx_bytes=%llu rx_packets=%llu rx_bytes=%llu "
                  "tx_errors=%llu rx_errors=%llu now_us=%llu\n",
                  (unsigned long long)dev->tx_packets,
                  (unsigned long long)dev->tx_bytes,
                  (unsigned long long)dev->rx_packets,
                  (unsigned long long)dev->rx_bytes,
                  (unsigned long long)dev->tx_errors,
                  (unsigned long long)dev->rx_errors,
                  (unsigned long long)dev->now_us);
}
