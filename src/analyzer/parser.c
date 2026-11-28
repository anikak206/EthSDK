/* parser.c - bounded Ethernet/VLAN/ARP/IPv4/ICMP/UDP/TCP decoder. */
#include <stdio.h>
#include <string.h>
#include "packet.h"
#include "hw_offload.h"

static uint32_t ip_from_bytes(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int available(size_t len, size_t offset, size_t needed)
{
    return offset <= len && needed <= len - offset;
}

const char *packet_status_string(packet_status status)
{
    switch (status) {
    case PKT_OK:             return "OK";
    case PKT_ERR_BAD_ARG:    return "bad argument";
    case PKT_ERR_TRUNCATED:  return "truncated";
    case PKT_ERR_UNSUPPORTED: return "unsupported";
    default:                 return "unknown";
    }
}

void packet_ip_string(uint32_t ip, char out[16])
{
    (void)snprintf(out, 16u, "%u.%u.%u.%u", (unsigned)(ip >> 24),
                   (unsigned)((ip >> 16) & 0xFFu),
                   (unsigned)((ip >> 8) & 0xFFu), (unsigned)(ip & 0xFFu));
}

void packet_flow_string(const packet_info *info, char *out, size_t cap)
{
    char src[16];
    char dst[16];

    if (out == NULL || cap == 0u) {
        return;
    }
    if (!info->has_ip) {
        (void)snprintf(out, cap, "non-IP ether_type=0x%04X", info->ether_type);
        return;
    }
    packet_ip_string(info->src_ip, src);
    packet_ip_string(info->dst_ip, dst);
    if (info->has_l4 && (info->l4_layer == LAYER_TCP ||
                         info->l4_layer == LAYER_UDP)) {
        (void)snprintf(out, cap, "%s:%u -> %s:%u proto=%u", src,
                       (unsigned)info->src_port, dst,
                       (unsigned)info->dst_port, (unsigned)info->ip_proto);
    } else {
        (void)snprintf(out, cap, "%s -> %s proto=%u", src, dst,
                       (unsigned)info->ip_proto);
    }
}

packet_status packet_parse(const uint8_t *frame, size_t len, packet_info *info)
{
    size_t offset;
    uint16_t ether_type;
    int vlan_tags = 0;
    uint32_t ihl;
    uint32_t tcp_data_offset;
    uint32_t total_len;
    uint32_t captured_ip;
    uint32_t declared_l4;
    uint32_t captured_l4;
    uint16_t checksum;

    if (frame == NULL || info == NULL) {
        return PKT_ERR_BAD_ARG;
    }
    memset(info, 0, sizeof(*info));
    info->frame_len = len;
    info->outer_layer = LAYER_ETHERNET;
    info->l4_layer = LAYER_NONE;
    if (len < 14u) {
        info->truncated = 1;
        return PKT_ERR_TRUNCATED;
    }

    memcpy(info->dst_mac, frame, 6u);
    memcpy(info->src_mac, frame + 6u, 6u);
    ether_type = ethsim_read_be16(frame + 12u);
    offset = 14u;

    /* At most two 802.1Q tags; keep the outer TCI for reporting. */
    while (ether_type == UINT16_C(0x8100) && vlan_tags < 2) {
        if (!available(len, offset, 4u)) {
            info->truncated = 1;
            info->ether_type = ether_type;
            return PKT_ERR_TRUNCATED;
        }
        if (!info->has_vlan) {
            info->has_vlan = 1;
            info->vlan_tci = ethsim_read_be16(frame + offset);
        }
        ether_type = ethsim_read_be16(frame + offset + 2u);
        offset += 4u;
        ++vlan_tags;
        info->outer_layer = LAYER_VLAN;
    }
    info->ether_type = ether_type;
    info->payload_offset = offset;

    if (ether_type == UINT16_C(0x0806)) { /* ARP */
        if (!info->has_vlan) {
            info->outer_layer = LAYER_ARP;
        }
        if (!available(len, offset, 28u)) {
            info->truncated = 1;
            return PKT_ERR_TRUNCATED;
        }
        info->has_arp = 1;
        info->arp_op = ethsim_read_be16(frame + offset + 6u);
        info->arp_spa = ip_from_bytes(frame + offset + 14u);
        info->arp_tpa = ip_from_bytes(frame + offset + 24u);
        info->payload_offset = offset + 28u;
        return PKT_OK;
    }
    if (ether_type != UINT16_C(0x0800)) { /* non-IP: nothing more to decode */
        return PKT_OK;
    }

    if (!info->has_vlan) {
        info->outer_layer = LAYER_IPV4;
    }
    if (!available(len, offset, 20u)) {
        info->truncated = 1;
        return PKT_ERR_TRUNCATED;
    }
    if ((frame[offset] >> 4) != 4u) {
        return PKT_ERR_UNSUPPORTED;
    }
    ihl = (uint32_t)(frame[offset] & 0x0Fu) * 4u;
    if (ihl < 20u || !available(len, offset, ihl)) {
        info->truncated = 1;
        return PKT_ERR_TRUNCATED;
    }

    total_len = ethsim_read_be16(frame + offset + 2u);
    info->has_ip = 1;
    info->src_ip = ip_from_bytes(frame + offset + 12u);
    info->dst_ip = ip_from_bytes(frame + offset + 16u);
    info->ip_proto = frame[offset + 9u];
    info->ip_ttl = frame[offset + 8u];
    info->ip_total_len = (uint16_t)total_len;
    info->ip_id = ethsim_read_be16(frame + offset + 4u);

    if (ethsim_cksum16(frame + offset, ihl, 0u) != 0u) {
        info->bad_ip_checksum = 1;
    }

    captured_ip = (uint32_t)len - (uint32_t)offset;
    if (total_len > captured_ip) {
        info->truncated = 1;
    }
    declared_l4 = total_len > ihl ? total_len - ihl : 0u;
    captured_l4 = captured_ip > ihl ? captured_ip - ihl : 0u;
    info->l4_len = declared_l4 < captured_l4 ? declared_l4 : captured_l4;
    info->l4_offset = offset + ihl;
    info->payload_offset = info->l4_offset;

    if (info->l4_len == 0u) {
        return info->truncated ? PKT_ERR_TRUNCATED : PKT_OK;
    }

    if (info->ip_proto == 1u) { /* ICMP */
        info->l4_layer = LAYER_ICMP;
        info->has_l4 = 1;
        info->payload_offset = info->l4_offset + 4u;
        info->payload_len = info->l4_len > 4u ? info->l4_len - 4u : 0u;
    } else if (info->ip_proto == 6u) { /* TCP */
        if (!available(len, info->l4_offset, 20u)) {
            info->truncated = 1;
            return PKT_ERR_TRUNCATED;
        }
        tcp_data_offset = (uint32_t)(frame[info->l4_offset + 12u] >> 4) * 4u;
        if (tcp_data_offset < 20u ||
            !available(len, info->l4_offset, tcp_data_offset)) {
            info->truncated = 1;
            return PKT_ERR_TRUNCATED;
        }
        info->l4_layer = LAYER_TCP;
        info->has_l4 = 1;
        info->src_port = ethsim_read_be16(frame + info->l4_offset);
        info->dst_port = ethsim_read_be16(frame + info->l4_offset + 2u);
        info->tcp_seq = ethsim_read_be32(frame + info->l4_offset + 4u);
        info->tcp_ack = ethsim_read_be32(frame + info->l4_offset + 8u);
        info->tcp_flags = frame[info->l4_offset + 13u];
        info->payload_offset = info->l4_offset + tcp_data_offset;
        info->payload_len =
            info->l4_len > tcp_data_offset ? info->l4_len - tcp_data_offset : 0u;
    } else if (info->ip_proto == 17u) { /* UDP */
        if (!available(len, info->l4_offset, 8u)) {
            info->truncated = 1;
            return PKT_ERR_TRUNCATED;
        }
        info->l4_layer = LAYER_UDP;
        info->has_l4 = 1;
        info->src_port = ethsim_read_be16(frame + info->l4_offset);
        info->dst_port = ethsim_read_be16(frame + info->l4_offset + 2u);
        {
            const uint16_t udp_len =
                ethsim_read_be16(frame + info->l4_offset + 4u);
            if (udp_len < 8u || (uint32_t)udp_len > info->l4_len) {
                info->truncated = 1;
            }
        }
        info->payload_offset = info->l4_offset + 8u;
        info->payload_len = info->l4_len > 8u ? info->l4_len - 8u : 0u;
    } else {
        return PKT_OK; /* unknown L4 protocol */
    }

    /* Verify the L4 checksum with the IPv4 pseudo-header. UDP allows zero
     * ("checksum not computed"); TCP never does. ICMP uses a different
     * checksum without a pseudo-header, and a short capture cannot be
     * checksummed meaningfully, so both are skipped. */
    if (!info->truncated &&
        (info->l4_layer == LAYER_TCP || info->l4_layer == LAYER_UDP) &&
        info->ip_total_len >= ihl + (uint32_t)info->l4_len) {
        checksum = ethsim_l4_checksum(frame + offset,
                                      frame + info->l4_offset, info->l4_len);
        if (checksum != 0u &&
            !(info->l4_layer == LAYER_UDP &&
              ethsim_read_be16(frame + info->l4_offset + 6u) == 0u)) {
            info->bad_l4_checksum = 1;
        }
    }
    return info->truncated ? PKT_ERR_TRUNCATED : PKT_OK;
}
