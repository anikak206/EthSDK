/* ethsdk.h - public, customer-facing EthSDK API (C11, stable C ABI).
 *
 * Version policy (semver):
 *   MAJOR: ABI or behavioural break, MINOR: additive API, PATCH: fixes.
 *   ETHSDK_ABI_VERSION changes only when a struct layout or calling contract
 *   changes. Opaque handles keep the ABI stable when internals grow.
 *
 * ABI notes for integrators:
 *   - All structs use fixed-width integers and are defined once here.
 *   - `ethsdk_device` is opaque: never allocate or copy it yourself.
 *   - Enum values are appended, never renumbered.
 *   - Callbacks are invoked synchronously from ethsdk_irq_handler(); the SDK
 *     does not create threads and takes no ownership of the user context.
 */
#ifndef ETHSDK_H
#define ETHSDK_H

#include <stdint.h>

#define ETHSDK_VERSION_MAJOR 0u
#define ETHSDK_VERSION_MINOR 2u
#define ETHSDK_VERSION_PATCH 0u
#define ETHSDK_VERSION_STRING "0.2.0"
#define ETHSDK_ABI_VERSION    1u

#if defined(_WIN32) && defined(ETHSDK_BUILD_SHARED)
#define ETHSDK_API __declspec(dllexport)
#elif defined(_WIN32) && defined(ETHSDK_USE_SHARED)
#define ETHSDK_API __declspec(dllimport)
#else
#define ETHSDK_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ETHSDK_OK            = 0,
    ETHSDK_ERR_INVALID   = -1, /* bad argument or config */
    ETHSDK_ERR_NOT_READY = -2, /* device not enabled/linked */
    ETHSDK_ERR_NO_RESOURCES = -3, /* ring full or allocation failure */
    ETHSDK_ERR_TIMEOUT   = -4
} ethsdk_status;

typedef enum {
    ETHSDK_LINK_DOWN = 0,
    ETHSDK_LINK_UP   = 1
} ethsdk_link_state;

/* Config: sizes, moderation, offloads. checksum_offload uses bits 0..2
 * (IPv4 header, TCP, UDP) and matches ETH_TXCKSUM_* in hw_regs.h. */
typedef struct ethsdk_config {
    uint32_t tx_ring_entries; /* power of two, 1..64 */
    uint32_t rx_ring_entries; /* power of two, 1..64 */
    uint32_t buffer_size;     /* <= 2048 */
    uint32_t rx_queues;       /* 1..4 */
    uint32_t coalesce_us;     /* interrupt moderation delay */
    uint32_t coalesce_pkts;   /* interrupt moderation packet threshold */
    uint8_t  checksum_offload;
    uint8_t  vlan_insert;
    uint8_t  vlan_strip;
    uint8_t  loopback;
    uint16_t vlan_tci;
    uint16_t reserved;        /* reserved for future use; set to zero */
} ethsdk_config;

typedef struct ethsdk_stats {
    uint64_t tx_packets;
    uint64_t tx_bytes;
    uint64_t rx_packets;
    uint64_t rx_bytes;
    uint64_t tx_errors;
    uint64_t rx_errors;
    uint64_t irq_count;
    uint64_t irq_coalesced;
    uint64_t rx_dropped;
} ethsdk_stats;

typedef struct ethsdk_link_info {
    int state;                /* ethsdk_link_state */
    uint32_t speed_mbps;      /* 0 when down */
    int full_duplex;
} ethsdk_link_info;

typedef struct ethsdk_device ethsdk_device; /* opaque handle */

/* Callback receives the ICR bits that were serviced by this handler call. */
typedef void (*ethsdk_irq_callback)(void *ctx, uint32_t mask);

ETHSDK_API void ethsdk_version(uint32_t *major, uint32_t *minor,
                               uint32_t *patch, uint32_t *abi);
ETHSDK_API const char *ethsdk_status_string(ethsdk_status status);

ETHSDK_API ethsdk_status ethsdk_default_config(ethsdk_config *config);
ETHSDK_API ethsdk_status ethsdk_init(ethsdk_device **out,
                                     const ethsdk_config *config);
ETHSDK_API void ethsdk_shutdown(ethsdk_device *dev);
ETHSDK_API ethsdk_status ethsdk_get_config(const ethsdk_device *dev,
                                           ethsdk_config *config);

ETHSDK_API ethsdk_status ethsdk_set_loopback(ethsdk_device *dev, int enabled);
ETHSDK_API ethsdk_status ethsdk_get_link(const ethsdk_device *dev,
                                         ethsdk_link_info *info);
/* Simulator-only control; a real SDK would read the PHY instead. */
ETHSDK_API ethsdk_status ethsdk_sim_set_link(ethsdk_device *dev, int up);

ETHSDK_API ethsdk_status ethsdk_tx(ethsdk_device *dev,
                                   const uint8_t *frame, uint32_t len);
/* Returns 1 when a frame was copied, 0 when no frame is ready, negative on error. */
ETHSDK_API int ethsdk_rx_poll(ethsdk_device *dev, uint32_t queue,
                              uint8_t *out, uint32_t cap,
                              uint32_t *len_out, uint32_t *status_out);

ETHSDK_API ethsdk_status ethsdk_set_irq_callback(ethsdk_device *dev,
                                                 ethsdk_irq_callback cb,
                                                 void *ctx);
ETHSDK_API ethsdk_status ethsdk_irq_handler(ethsdk_device *dev);
ETHSDK_API ethsdk_status ethsdk_tick(ethsdk_device *dev, uint64_t now_us);
ETHSDK_API ethsdk_status ethsdk_get_stats(const ethsdk_device *dev,
                                          ethsdk_stats *stats);

#ifdef __cplusplus
}
#endif

#endif /* ETHSDK_H */
