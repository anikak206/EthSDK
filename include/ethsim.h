/* ethsim.h - public API of the simulated NIC ("silicon" layer).
 *
 * This layer is deliberately separate from the customer SDK (include/ethsdk.h,
 * Part 2): the SDK presents a stable product interface, while this header
 * exposes the hardware model used by tools and unit tests.
 */
#ifndef ETHSDK_ETHSIM_H
#define ETHSDK_ETHSIM_H

#include <stdint.h>
#include "hw_regs.h"
#include "hw_ring.h"
#include "hw_phy.h"

#define ETHSIM_MAX_QUEUES 4u

typedef struct {
    /* MMIO register file. Index by (offset >> 2); volatile on purpose. */
    volatile uint32_t regs[ETH_REG_COUNT];

    /* Simulated DMA memory: descriptors plus packet buffers. */
    ethsim_desc tx_desc[ETHSIM_RING_MAX];
    ethsim_desc rx_desc[ETHSIM_MAX_QUEUES][ETHSIM_RING_MAX];
    uint8_t tx_buffers[ETHSIM_RING_MAX * ETHSIM_BUFFER_MAX];
    uint8_t rx_buffers[ETHSIM_MAX_QUEUES][ETHSIM_RING_MAX * ETHSIM_BUFFER_MAX];

    ethsim_ring tx_ring;
    ethsim_ring rx_ring[ETHSIM_MAX_QUEUES];
    ethsim_phy phy;

    uint32_t ring_entries;
    uint32_t buffer_size;
    uint32_t queues;

    /* Interrupt controller state (software model of a hardware coalescer). */
    uint64_t now_us;
    uint32_t coalesce_us;
    uint32_t coalesce_pkts;
    uint32_t armed_mask;
    uint32_t armed_events;
    uint32_t armed_since_us;
    uint32_t irq_fired;
    uint32_t irq_coalesced;

    /* Statistics visible to the SDK's stats API. */
    uint64_t tx_packets;
    uint64_t tx_bytes;
    uint64_t rx_packets;
    uint64_t rx_bytes;
    uint64_t tx_errors;
    uint64_t rx_errors;
} ethsim_device;

/* Heap-create/destroy: the device contains >256 KiB of simulated RAM. */
ethsim_device *ethsim_create(uint32_t ring_entries, uint32_t buffer_size,
                             uint32_t queues);
void ethsim_destroy(ethsim_device *dev);

/* Reset all state to the power-on condition. */
void ethsim_reset(ethsim_device *dev);

/* MMIO access: register side effects (reset, TX kick, MDIO, W1C) live here. */
uint32_t ethsim_mmio_read(ethsim_device *dev, uint32_t offset);
void ethsim_mmio_write(ethsim_device *dev, uint32_t offset, uint32_t value);

/* Data path. */
int ethsim_tx_send(ethsim_device *dev, const uint8_t *frame, uint32_t len);
int ethsim_tx_complete(ethsim_device *dev);
int ethsim_rx_inject(ethsim_device *dev, const uint8_t *frame, uint32_t len,
                     uint32_t queue);
int ethsim_rx_poll(ethsim_device *dev, uint32_t queue, uint8_t *out,
                   uint32_t out_cap, uint32_t *len_out, uint32_t *status_out);

/* Time advances the coalescing timer and PHY autoneg machine. */
void ethsim_tick(ethsim_device *dev, uint64_t now_us);

/* Interrupt helpers used by the SDK handler and by debug tools. */
void ethsim_irq_configure(ethsim_device *dev, uint32_t us, uint32_t pkts);
void ethsim_irq_raise(ethsim_device *dev, uint32_t mask);
void ethsim_irq_tick(ethsim_device *dev, uint64_t now_us);
uint32_t ethsim_irq_pending(const ethsim_device *dev);
void ethsim_irq_ack(ethsim_device *dev, uint32_t mask);

/* Convenience queries. */
int ethsim_link_up(const ethsim_device *dev);
int ethsim_loopback_enabled(const ethsim_device *dev);

#endif /* ETHSDK_ETHSIM_H */
