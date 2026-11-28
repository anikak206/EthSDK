/* hw_offload.h - checksum, VLAN and RSS helpers used by the simulated NIC.
 *
 * These are pure functions over byte buffers: they are also convenient test
 * vectors, because the same code runs on the "hardware" TX path and can be
 * called directly from unit tests.
 */
#ifndef ETHSDK_HW_OFFLOAD_H
#define ETHSDK_HW_OFFLOAD_H

#include <stdint.h>

uint16_t ethsim_read_be16(const uint8_t *p);
uint32_t ethsim_read_be32(const uint8_t *p);
void ethsim_write_be16(uint8_t *p, uint16_t value);
void ethsim_write_be32(uint8_t *p, uint32_t value);

/* Internet-checksum accumulator and finalizer (RFC 1071). */
void ethsim_cksum_accumulate(const uint8_t *data, uint32_t len, uint32_t *sum);
uint16_t ethsim_cksum_final(uint32_t sum);
uint16_t ethsim_cksum16(const uint8_t *data, uint32_t len, uint16_t seed);

/* IPv4 header checksum and TCP/UDP checksum with the IPv4 pseudo-header. */
/* Mutates the checksum field to zero before summing, like a TX offload engine. */
uint16_t ethsim_ipv4_checksum(uint8_t *ip_header, uint32_t header_len);
uint16_t ethsim_l4_checksum(const uint8_t *ip_header, const uint8_t *l4,
                            uint32_t l4_len);

/* VLAN tag insertion/stripping at Ethernet offset 12. Return 0 on success. */
int ethsim_vlan_insert(uint8_t *frame, uint32_t *len, uint16_t tci,
                       uint32_t max_len);
int ethsim_vlan_strip(uint8_t *frame, uint32_t *len, uint16_t *tci);

/* Deterministic FNV-1a based hash of the L3/L4 flow tuple. */
uint32_t ethsim_rss_hash(const uint8_t *frame, uint32_t len);
uint32_t ethsim_rss_queue(const uint8_t *frame, uint32_t len, uint32_t queues);

#endif /* ETHSDK_HW_OFFLOAD_H */
