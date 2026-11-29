/* ring.c - descriptor ring mechanics shared by TX and RX paths. */
#include <string.h>
#include "hw_ring.h"
#include "debug_log.h"

static int is_power_of_two(uint32_t value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

void ethsim_ring_init(ethsim_ring *ring, ethsim_desc *desc, uint8_t *buffers,
                      uint32_t size, uint32_t buf_size)
{
    uint32_t i;

    if (ring == NULL) {
        return;
    }
    ring->desc = NULL;
    ring->buffers = NULL;
    ring->size = 0u;
    ring->buf_size = 0u;
    ring->head = 0u;
    ring->tail = 0u;
    if (desc == NULL || buffers == NULL) {
        return;
    }
    if (!is_power_of_two(size) || size > ETHSIM_RING_MAX ||
        buf_size == 0u || buf_size > ETHSIM_BUFFER_MAX) {
        return;
    }

    ring->desc = desc;
    ring->buffers = buffers;
    ring->size = size;
    ring->buf_size = buf_size;
    ring->head = 0u;
    ring->tail = 0u;

    for (i = 0u; i < size; ++i) {
        desc[i].addr = i * buf_size;
        desc[i].len = 0u;
        desc[i].ctrl = 0u;
        desc[i].status = 0u;
    }
}

int ethsim_ring_tx_submit(ethsim_ring *ring, const uint8_t *frame, uint32_t len,
                          uint32_t ctrl_flags)
{
    uint32_t idx;
    ethsim_desc *desc;

    if (ring == NULL || frame == NULL || ring->desc == NULL || len == 0u ||
        len > ring->buf_size || ring->size == 0u) {
        return -1;
    }

    idx = ring->tail & (ring->size - 1u);
    desc = &ring->desc[idx];
    if ((desc->ctrl & ETHSIM_DESC_OWN) != 0u) {
        ETH_LOG_WARN("ring", "TX submit: slot %u still device-owned "
                     "(head=%u tail=%u)", (unsigned)idx,
                     (unsigned)ring->head, (unsigned)ring->tail);
        return -1; /* slot still owned by the device: ring full */
    }
    ETH_LOG_TRACE("ring", "TX submit: slot=%u len=%u tail=%u",
                  (unsigned)idx, (unsigned)len, (unsigned)ring->tail);

    memcpy(ring->buffers + idx * ring->buf_size, frame, len);
    desc->len = len;
    desc->ctrl = (ctrl_flags | ETHSIM_DESC_EOP | ETHSIM_DESC_OWN) &
                 (ETHSIM_DESC_OWN | ETHSIM_DESC_EOP | ETHSIM_DESC_CKSUM |
                  ETHSIM_DESC_VLAN);
    desc->status = 0u;
    ring->tail = (ring->tail + 1u) & (ring->size - 1u);
    return 0;
}

int ethsim_ring_tx_reap(ethsim_ring *ring, uint32_t *len_out, uint32_t *status_out)
{
    uint32_t idx;
    ethsim_desc *desc;

    if (ring == NULL || ring->desc == NULL || ring->size == 0u) {
        return 0;
    }

    idx = ring->head & (ring->size - 1u);
    desc = &ring->desc[idx];

    /* head == tail is empty only when the slot is host-owned; a full ring
     * also has head == tail, but its descriptor is device-owned. */
#if defined(ETHSDK_INJECT_BUGS)
    /* BUG CASE-01: "head == tail means empty" forgets the full-ring case,
     * so a completely filled TX ring never completes (see docs/cases/CASE-01). */
    if (ring->head == ring->tail) {
        return 0;
    }
#else
    if (ring->head == ring->tail && (desc->ctrl & ETHSIM_DESC_OWN) == 0u) {
        return 0;
    }
#endif
    if ((desc->ctrl & ETHSIM_DESC_OWN) == 0u) {
        return 0;
    }

    if (len_out != NULL) {
        *len_out = desc->len;
    }
    if (status_out != NULL) {
        *status_out = ETHSIM_STS_DONE | (desc->len & ETHSIM_STS_LEN_MASK);
    }

    desc->ctrl &= ~ETHSIM_DESC_OWN; /* hand the buffer back to the host */
    ring->head = (ring->head + 1u) & (ring->size - 1u);
    return 1;
}

int ethsim_ring_rx_inject(ethsim_ring *ring, const uint8_t *frame, uint32_t len,
                          uint32_t status_flags)
{
    uint32_t idx;
    ethsim_desc *desc;

    if (ring == NULL || frame == NULL || ring->desc == NULL || len == 0u ||
        len > ring->buf_size || ring->size == 0u) {
        return -1;
    }

    idx = ring->tail & (ring->size - 1u);
    desc = &ring->desc[idx];
    if ((desc->ctrl & ETHSIM_DESC_OWN) == 0u) {
        return -1; /* host still holds this buffer */
    }

    memcpy(ring->buffers + idx * ring->buf_size, frame, len);
    desc->len = len;
    desc->ctrl = 0u; /* host now owns the received frame */
    desc->status = (status_flags & ~ETHSIM_STS_LEN_MASK) |
                   (len & ETHSIM_STS_LEN_MASK);
    ring->tail = (ring->tail + 1u) & (ring->size - 1u);
    return 0;
}

int ethsim_ring_rx_poll(ethsim_ring *ring, uint8_t *out, uint32_t out_cap,
                        uint32_t *len_out, uint32_t *status_out)
{
    uint32_t idx;
    uint32_t copy_len;
    ethsim_desc *desc;

    if (ring == NULL || out == NULL || ring->desc == NULL || ring->size == 0u) {
        return -1;
    }
    if (ring->head == ring->tail) {
        if (len_out != NULL) {
            *len_out = 0u;
        }
        return 0; /* no packet ready */
    }

    idx = ring->head & (ring->size - 1u);
    desc = &ring->desc[idx];
    if ((desc->ctrl & ETHSIM_DESC_OWN) != 0u || desc->len > ring->buf_size) {
        return -1; /* inconsistent descriptor: device still owns it */
    }

    copy_len = desc->len < out_cap ? desc->len : out_cap;
    memcpy(out, ring->buffers + idx * ring->buf_size, copy_len);
    if (len_out != NULL) {
        *len_out = desc->len;
    }
    if (status_out != NULL) {
        *status_out = desc->status;
    }

    desc->ctrl = ETHSIM_DESC_OWN; /* re-arm: give the buffer back to hardware */
    desc->status = 0u;
    ring->head = (ring->head + 1u) & (ring->size - 1u);
    return 1;
}

void ethsim_ring_rx_rearm(ethsim_ring *ring)
{
    uint32_t i;

    if (ring == NULL || ring->desc == NULL || ring->size == 0u) {
        return;
    }
    for (i = 0u; i < ring->size; ++i) {
        ring->desc[i].ctrl = ETHSIM_DESC_OWN;
        ring->desc[i].status = 0u;
        ring->desc[i].len = 0u;
    }
    ring->head = 0u;
    ring->tail = 0u;
}

uint32_t ethsim_ring_tx_busy_count(const ethsim_ring *ring)
{
    uint32_t i;
    uint32_t busy = 0u;

    if (ring == NULL || ring->desc == NULL) {
        return 0u;
    }
    for (i = 0u; i < ring->size; ++i) {
        if ((ring->desc[i].ctrl & ETHSIM_DESC_OWN) != 0u) {
            ++busy;
        }
    }
    return busy;
}
