/* packet.h - protocol parser shared by the pcap reader and live capture.
 *
 * Bounds checks are explicit at every layer: a captured frame may be shorter
 * than its own headers claim, and that is reported as a truncation anomaly
 * rather than causing an out-of-bounds read.
 */
#ifndef ETHSDK_PACKET_H
#define ETHSDK_PACKET_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    PKT_OK           = 0,
    PKT_ERR_BAD_ARG  = -1,
    PKT_ERR_TRUNCATED = -2,
    PKT_ERR_UNSUPPORTED = -3
} packet_status;

typedef enum {
    LAYER_NONE = 0,
    LAYER_ETHERNET,
    LAYER_VLAN,
    LAYER_ARP,
    LAYER_IPV4,
    LAYER_ICMP,
    LAYER_UDP,
    LAYER_TCP
} packet_layer;

/* TCP flags we count for flow/anomaly statistics. */
#define TCP_FIN 0x01u
#define TCP_SYN 0x02u
#define TCP_RST 0x04u
#define TCP_ACK 0x10u

typedef struct {
    size_t frame_len;
    uint8_t dst_mac[6];
    uint8_t src_mac[6];
    uint16_t ether_type;     /* after optional VLAN tag */
    packet_layer outer_layer; /* VLAN, ARP or IPv4 */
    packet_layer l4_layer;    /* ICMP, UDP, TCP or NONE */

    int has_vlan;
    uint16_t vlan_tci;

    int has_arp;
    uint16_t arp_op;
    uint32_t arp_spa;
    uint32_t arp_tpa;

    int has_ip;
    uint32_t src_ip;         /* host-order: 192.168.0.1 -> 0xC0A80001 */
    uint32_t dst_ip;
    uint8_t ip_proto;
    uint8_t ip_ttl;
    uint16_t ip_total_len;
    uint16_t ip_id;

    int has_l4;
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t tcp_seq;
    uint32_t tcp_ack;
    uint8_t tcp_flags;

    size_t l4_offset;
    size_t l4_len;
    size_t payload_offset;
    size_t payload_len;

    int truncated;
    int bad_ip_checksum;
    int bad_l4_checksum;
} packet_info;

packet_status packet_parse(const uint8_t *frame, size_t len, packet_info *info);
const char *packet_status_string(packet_status status);

/* "192.168.0.1" style rendering without inet_ntoa (portable across platforms). */
void packet_ip_string(uint32_t ip, char out[16]);
/* e.g. "192.168.0.1:1234 -> 192.168.0.2:80 proto=6" */
void packet_flow_string(const packet_info *info, char *out, size_t cap);

#endif /* ETHSDK_PACKET_H */
