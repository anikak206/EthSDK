/* hw_ring.h - DMA-style descriptor rings.
 *
 * A descriptor is owned either by the host (OWN=0) or by the device (OWN=1).
 * TX: host fills a slot and hands it to the device; the device completes it.
 * RX: device fills a slot and hands it to the host; the host re-arms it.
 * Head/tail indices wrap using a power-of-two mask, as on real rings.
 */
#ifndef ETHSDK_HW_RING_H
#define ETHSDK_HW_RING_H

#include <stdint.h>

#define ETHSIM_RING_MAX   64u
#define ETHSIM_BUFFER_MAX 2048u

/* Descriptor control bits. */
#define ETHSIM_DESC_OWN   UINT32_C(0x00000001)
#define ETHSIM_DESC_EOP   UINT32_C(0x00000002)
#define ETHSIM_DESC_CKSUM UINT32_C(0x00000004)
#define ETHSIM_DESC_VLAN  UINT32_C(0x00000008)

/* Status bits; the low 16 bits carry the frame length. */
#define ETHSIM_STS_LEN_MASK      UINT32_C(0x0000FFFF)
#define ETHSIM_STS_DONE          UINT32_C(0x00010000)
#define ETHSIM_STS_ERR           UINT32_C(0x00020000)
#define ETHSIM_STS_VLAN_STRIPPED UINT32_C(0x00040000)
#define ETHSIM_STS_CKSUM_BAD     UINT32_C(0x00080000)

typedef struct {
    volatile uint32_t addr;   /* offset into the simulated DMA buffer pool */
    volatile uint32_t len;    /* bytes in the buffer */
    volatile uint32_t ctrl;   /* ETHSIM_DESC_* flags */
    volatile uint32_t status; /* ETHSIM_STS_* flags | length */
} ethsim_desc;

typedef struct {
    ethsim_desc *desc;
    uint8_t *buffers;
    uint32_t size;      /* descriptor count, power of two */
    uint32_t buf_size;  /* bytes per buffer */
    volatile uint32_t head;
    volatile uint32_t tail;
} ethsim_ring;

/* size must be a power of two <= ETHSIM_RING_MAX; buf_size <= ETHSIM_BUFFER_MAX. */
void ethsim_ring_init(ethsim_ring *ring, ethsim_desc *desc, uint8_t *buffers,
                      uint32_t size, uint32_t buf_size);

/* Host side: hand one frame to the device. Returns 0 on success, -1 if full
 * or if the frame does not fit in one buffer. */
int ethsim_ring_tx_submit(ethsim_ring *ring, const uint8_t *frame, uint32_t len,
                          uint32_t ctrl_flags);

/* Device side: complete the descriptor at head. Returns 1 and reports its
 * length/status if the device owns it, 0 if there is no work. */
int ethsim_ring_tx_reap(ethsim_ring *ring, uint32_t *len_out, uint32_t *status_out);

/* Device side: place a received frame in the next free RX slot. */
int ethsim_ring_rx_inject(ethsim_ring *ring, const uint8_t *frame, uint32_t len,
                          uint32_t status_flags);

/* Host side: consume the frame at head and re-arm the descriptor for reuse. */
int ethsim_ring_rx_poll(ethsim_ring *ring, uint8_t *out, uint32_t out_cap,
                        uint32_t *len_out, uint32_t *status_out);

/* Put every RX descriptor back in device-owned state (ring reset/post). */
void ethsim_ring_rx_rearm(ethsim_ring *ring);

/* Number of descriptors currently awaiting device completion on TX. */
uint32_t ethsim_ring_tx_busy_count(const ethsim_ring *ring);

#endif /* ETHSDK_HW_RING_H */
