/* offload.c - checksums, VLAN tags and RSS hashing.
 *
 * All writes of multi-byte network-order fields go through read_be/write_be
 * helpers. This is both readable and the natural place where the deliberate
 * endianness regression is injected (see docs/cases/CASE-03.md).
 */
#include <string.h>
#include "hw_offload.h"
#include "debug_log.h"

uint16_t ethsim_read_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

uint32_t ethsim_read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

void ethsim_write_be16(uint8_t *p, uint16_t value)
{
#if defined(ETHSDK_INJECT_BUGS)
    /* BUG CASE-03: little-endian write into a network-order field. Every
     * checksum and VLAN TCI emitted by the offload engine is byte-swapped
     * (see docs/cases/CASE-03). */
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
#else
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
#endif
}

void ethsim_write_be32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

void ethsim_cksum_accumulate(const uint8_t *data, uint32_t len, uint32_t *sum)
{
    uint32_t i;

    if (data == NULL || sum == NULL) {
        return;
    }
    for (i = 0u; i + 1u < len; i += 2u) {
        *sum += ((uint32_t)data[i] << 8) | (uint32_t)data[i + 1u];
    }
    if (i < len) {
        *sum += (uint32_t)data[i] << 8; /* pad odd tail with zero */
    }
}

uint16_t ethsim_cksum_final(uint32_t sum)
{
    while ((sum >> 16) != 0u) {
        sum = (sum & UINT32_C(0xFFFF)) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

uint16_t ethsim_cksum16(const uint8_t *data, uint32_t len, uint16_t seed)
{
    uint32_t sum = (uint32_t)seed;
    ethsim_cksum_accumulate(data, len, &sum);
    return ethsim_cksum_final(sum);
}

uint16_t ethsim_ipv4_checksum(uint8_t *ip_header, uint32_t header_len)
{
    if (ip_header == NULL || header_len < 20u) {
        return 0u;
    }

    /* Fold the checksum field itself as zero, as required by RFC 1071. */
    ethsim_write_be16(ip_header + 10, 0u);
    return ethsim_cksum16(ip_header, header_len, 0u);
}

uint16_t ethsim_l4_checksum(const uint8_t *ip_header, const uint8_t *l4,
                            uint32_t l4_len)
{
    uint8_t pseudo[12];
    uint32_t sum = 0u;
    uint32_t ihl;
    uint32_t total_len;

    if (ip_header == NULL || l4 == NULL) {
        return 0u;
    }

    ihl = (uint32_t)(ip_header[0] & 0x0Fu) * 4u;
    if (ihl < 20u) {
        return 0u;
    }
    total_len = ethsim_read_be16(ip_header + 2);
    if (total_len < ihl + l4_len) {
        return 0u;
    }

    /* Pseudo-header: src IP, dst IP, zero, protocol, TCP/UDP length. */
    memcpy(pseudo, ip_header + 12, 8);
    pseudo[8] = 0u;
    pseudo[9] = ip_header[9];
    ethsim_write_be16(pseudo + 10, (uint16_t)l4_len);

    ethsim_cksum_accumulate(pseudo, sizeof(pseudo), &sum);
    ethsim_cksum_accumulate(l4, l4_len, &sum);
    return ethsim_cksum_final(sum);
}

int ethsim_vlan_insert(uint8_t *frame, uint32_t *len, uint16_t tci,
                       uint32_t max_len)
{
    if (frame == NULL || len == NULL || *len < 14u || *len + 4u > max_len) {
        return -1;
    }

    ETH_LOG_DEBUG("offload", "vlan insert: tci=0x%X len=%u->%u",
                  (unsigned)tci, (unsigned)*len, (unsigned)(*len + 4u));
    /* dst(6) | src(6) | ethertype(2) -> insert 802.1Q tag before ethertype. */
    memmove(frame + 16, frame + 12, (size_t)*len - 12u);
    ethsim_write_be16(frame + 12, UINT16_C(0x8100));
    ethsim_write_be16(frame + 14, tci);
    *len += 4u;
    return 0;
}

int ethsim_vlan_strip(uint8_t *frame, uint32_t *len, uint16_t *tci)
{
    if (frame == NULL || len == NULL || *len < 18u ||
        ethsim_read_be16(frame + 12) != UINT16_C(0x8100)) {
        return -1;
    }

    if (tci != NULL) {
        *tci = ethsim_read_be16(frame + 14);
    }
    ETH_LOG_DEBUG("offload", "vlan strip: tci=0x%X len=%u",
                  tci != NULL ? (unsigned)*tci : 0u, (unsigned)*len);
    memmove(frame + 12, frame + 16, (size_t)*len - 16u);
#if defined(ETHSDK_INJECT_BUGS)
    /* BUG CASE-04: the 4-byte tag is removed from the bytes but not from
     * the reported length, so consumers read a stale trailer
     * (see docs/cases/CASE-04). */
#else
    *len -= 4u;
#endif
    return 0;
}

uint32_t ethsim_rss_hash(const uint8_t *frame, uint32_t len)
{
    uint32_t hash = UINT32_C(0x811C9DC5); /* FNV-1a offset basis */
    uint32_t i;
    uint32_t start;
    uint32_t count;

    if (frame == NULL || len == 0u) {
        return 0u;
    }

    /* Hash the flow tuple when present; otherwise hash the whole frame. */
    if (len >= 34u && ethsim_read_be16(frame + 12) == UINT16_C(0x0800)) {
        const uint8_t proto = frame[23];
        start = 26u; /* src IP */
        count = 8u;  /* src IP + dst IP */
        if ((proto == 6u || proto == 17u) && len >= 38u) {
            count = 12u; /* plus the two ports */
        }
    } else if (len >= 38u && ethsim_read_be16(frame + 12) == UINT16_C(0x8100) &&
               ethsim_read_be16(frame + 16) == UINT16_C(0x0800)) {
        const uint8_t proto = frame[27];
        start = 30u;
        count = 8u;
        if ((proto == 6u || proto == 17u) && len >= 42u) {
            count = 12u;
        }
    } else {
        start = 0u;
        count = len;
    }

    if (start + count > len) {
        count = len - start;
    }
    for (i = 0u; i < count; ++i) {
        hash ^= frame[start + i];
        hash *= UINT32_C(0x01000193); /* FNV prime */
    }
    return hash;
}

uint32_t ethsim_rss_queue(const uint8_t *frame, uint32_t len, uint32_t queues)
{
    if (queues == 0u) {
        queues = 1u;
    }
    if (queues > 4u) {
        queues = 4u;
    }
    return ethsim_rss_hash(frame, len) % queues;
}
