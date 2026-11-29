/* Unit tests for the bounded packet parser. */
#include <string.h>
#include "unity.h"
#include "packet.h"
#include "hw_offload.h"

#define IP_A_BYTES 192u, 168u, 0u, 1u
#define IP_B_BYTES 192u, 168u, 0u, 2u

static const uint8_t eth_ip[14] = {
    0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x02,
    0x08, 0x00
};

static void put_ip(uint8_t *p, uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    p[0] = a;
    p[1] = b;
    p[2] = c;
    p[3] = d;
}

static void finish_ip(uint8_t *ip, uint16_t total_len, uint8_t proto)
{
    /* The stack frame is not zero-initialised. Clear the whole IPv4 header so
     * TOS, ID and flags/fragment bytes cannot leak uninitialised data into the
     * checksum or into packet_parse()'s ip_id field. */
    memset(ip, 0, 20u);
    ip[0] = 0x45u;
    ethsim_write_be16(ip + 2u, total_len);
    ip[8] = 64u;
    ip[9] = proto;
    put_ip(ip + 12u, IP_A_BYTES);
    put_ip(ip + 16u, IP_B_BYTES);
    ethsim_write_be16(ip + 10u, 0u);
    ethsim_write_be16(ip + 10u, ethsim_cksum16(ip, 20u, 0u));
}

static size_t build_udp(uint8_t *frame, int corrupt_ip, int corrupt_l4,
                        int zero_checksum)
{
    uint8_t *ip = frame + 14u;
    uint8_t *udp = ip + 20u;
    uint16_t sum;

    memcpy(frame, eth_ip, sizeof(eth_ip));
    finish_ip(ip, 32u, 17u);
    ethsim_write_be16(udp, 1234u);
    ethsim_write_be16(udp + 2u, 53u);
    ethsim_write_be16(udp + 4u, 12u);
    ethsim_write_be16(udp + 6u, 0u);
    memcpy(udp + 8u, "DATA", 4u);

    sum = zero_checksum ? 0u : ethsim_l4_checksum(ip, udp, 12u);
    ethsim_write_be16(udp + 6u, sum);
    if (corrupt_ip) {
        ip[11] ^= 0x01u;
    }
    if (corrupt_l4) {
        udp[9] ^= 0xFFu;
    }
    return 46u;
}

static size_t build_tcp_options(uint8_t *frame)
{
    uint8_t *ip = frame + 14u;
    uint8_t *tcp = ip + 20u;

    memcpy(frame, eth_ip, sizeof(eth_ip));
    finish_ip(ip, 47u, 6u);
    /* The 24-byte TCP header includes urgent-pointer and option bytes that the
     * L4 checksum still covers; start from a defined value. */
    memset(tcp, 0, 27u);
    ethsim_write_be16(tcp, 1234u);
    ethsim_write_be16(tcp + 2u, 80u);
    ethsim_write_be32(tcp + 4u, 0x11223344u);
    ethsim_write_be32(tcp + 8u, 0x55667788u);
    tcp[12] = 0x60u; /* 24-byte header (one NOP + one MSS option is enough) */
    tcp[13] = TCP_ACK;
    ethsim_write_be16(tcp + 14u, 8192u);
    ethsim_write_be16(tcp + 16u, 0u);
    memcpy(tcp + 24u, "abc", 3u);
    ethsim_write_be16(tcp + 16u, ethsim_l4_checksum(ip, tcp, 27u));
    return 61u;
}

static size_t build_icmp(uint8_t *frame)
{
    uint8_t *ip = frame + 14u;
    uint8_t *icmp = ip + 20u;

    memcpy(frame, eth_ip, sizeof(eth_ip));
    finish_ip(ip, 28u, 1u);
    icmp[0] = 8u;
    ethsim_write_be16(icmp + 2u, 0u);
    ethsim_write_be16(icmp + 4u, 1u);
    ethsim_write_be16(icmp + 6u, 1u);
    memcpy(icmp + 8u, "PING", 4u);
    ethsim_write_be16(icmp + 2u, ethsim_cksum16(icmp, 12u, 0u));
    return 42u;
}

static size_t build_arp(uint8_t *frame)
{
    uint8_t *arp = frame + 14u;

    memcpy(frame, eth_ip, sizeof(eth_ip));
    frame[12] = 0x08u;
    frame[13] = 0x06u;
    ethsim_write_be16(arp, 1u);
    ethsim_write_be16(arp + 2u, 0x0800u);
    arp[4] = 6u;
    arp[5] = 4u;
    ethsim_write_be16(arp + 6u, 1u);
    memcpy(arp + 8u, eth_ip + 6u, 6u);
    put_ip(arp + 14u, IP_A_BYTES);
    put_ip(arp + 24u, IP_B_BYTES);
    return 42u;
}

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_bad_args_and_short_frame(void)
{
    uint8_t frame[128];
    packet_info info;

    TEST_ASSERT_EQUAL_INT(PKT_ERR_BAD_ARG, packet_parse(NULL, 14u, &info));
    TEST_ASSERT_EQUAL_INT(PKT_ERR_BAD_ARG, packet_parse(frame, 14u, NULL));
    TEST_ASSERT_EQUAL_STRING("bad argument", packet_status_string(PKT_ERR_BAD_ARG));
    TEST_ASSERT_EQUAL_STRING("OK", packet_status_string(PKT_OK));
    TEST_ASSERT_EQUAL_STRING("truncated", packet_status_string(PKT_ERR_TRUNCATED));
    TEST_ASSERT_EQUAL_STRING("unknown", packet_status_string((packet_status)99));

    memset(frame, 0, sizeof(frame));
    TEST_ASSERT_EQUAL_INT(PKT_ERR_TRUNCATED, packet_parse(frame, 13u, &info));
    TEST_ASSERT_EQUAL_INT(1, info.truncated);
    TEST_ASSERT_EQUAL_UINT32(13u, (uint32_t)info.frame_len);
}

static void test_udp_parse_and_string_helpers(void)
{
    uint8_t frame[128];
    packet_info info;
    char text[128];

    TEST_ASSERT_EQUAL_UINT32(46u, (uint32_t)build_udp(frame, 0, 0, 0));
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, 46u, &info));
    TEST_ASSERT_EQUAL_UINT16(0x0800u, info.ether_type);
    TEST_ASSERT_EQUAL_INT(LAYER_IPV4, info.outer_layer);
    TEST_ASSERT_EQUAL_INT(LAYER_UDP, info.l4_layer);
    TEST_ASSERT_EQUAL_INT(1, info.has_ip);
    TEST_ASSERT_EQUAL_INT(1, info.has_l4);
    TEST_ASSERT_EQUAL_UINT32(0xC0A80001u, info.src_ip);
    TEST_ASSERT_EQUAL_UINT32(0xC0A80002u, info.dst_ip);
    TEST_ASSERT_EQUAL_UINT16(1234u, info.src_port);
    TEST_ASSERT_EQUAL_UINT16(53u, info.dst_port);
    TEST_ASSERT_EQUAL_UINT16(32u, info.ip_total_len);
    TEST_ASSERT_EQUAL_UINT8(64u, info.ip_ttl);
    TEST_ASSERT_EQUAL_UINT32(34u, (uint32_t)info.l4_offset);
    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)info.l4_len);
    TEST_ASSERT_EQUAL_UINT32(42u, (uint32_t)info.payload_offset);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)info.payload_len);
    TEST_ASSERT_EQUAL_INT(0, info.truncated);
    TEST_ASSERT_EQUAL_INT(0, info.bad_ip_checksum);
    TEST_ASSERT_EQUAL_INT(0, info.bad_l4_checksum);

    packet_ip_string(info.src_ip, text);
    TEST_ASSERT_EQUAL_STRING("192.168.0.1", text);
    packet_flow_string(&info, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("192.168.0.1:1234 -> 192.168.0.2:53 proto=17", text);
    packet_flow_string(&info, NULL, 0u); /* must not crash */
}

static void test_checksum_anomalies(void)
{
    uint8_t frame[128];
    packet_info info;

    (void)build_udp(frame, 1, 0, 0);
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, 46u, &info));
    TEST_ASSERT_EQUAL_INT(1, info.bad_ip_checksum);
    TEST_ASSERT_EQUAL_INT(0, info.bad_l4_checksum);

    (void)build_udp(frame, 0, 1, 0);
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, 46u, &info));
    TEST_ASSERT_EQUAL_INT(0, info.bad_ip_checksum);
    TEST_ASSERT_EQUAL_INT(1, info.bad_l4_checksum);

    /* UDP checksum zero means "not computed" and is legal over IPv4. */
    (void)build_udp(frame, 0, 0, 1);
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, 46u, &info));
    TEST_ASSERT_EQUAL_INT(0, info.bad_l4_checksum);
}

static void test_tcp_with_header_options(void)
{
    uint8_t frame[128];
    packet_info info;

    TEST_ASSERT_EQUAL_UINT32(61u, (uint32_t)build_tcp_options(frame));
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, 61u, &info));
    TEST_ASSERT_EQUAL_INT(LAYER_TCP, info.l4_layer);
    TEST_ASSERT_EQUAL_UINT16(80u, info.dst_port);
    TEST_ASSERT_EQUAL_UINT32(0x11223344u, info.tcp_seq);
    TEST_ASSERT_EQUAL_UINT32(0x55667788u, info.tcp_ack);
    TEST_ASSERT_EQUAL_UINT8(TCP_ACK, info.tcp_flags);
    TEST_ASSERT_EQUAL_UINT32(58u, (uint32_t)info.payload_offset);
    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)info.payload_len);
    TEST_ASSERT_EQUAL_INT(0, info.bad_l4_checksum);
}

static void test_vlan_arp_and_icmp(void)
{
    uint8_t frame[128];
    packet_info info;
    size_t len;

    len = build_udp(frame, 0, 0, 0);
    memmove(frame + 16u, frame + 12u, len - 12u);
    ethsim_write_be16(frame + 12u, 0x8100u);
    ethsim_write_be16(frame + 14u, 100u);
    len += 4u;
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, len, &info));
    TEST_ASSERT_EQUAL_INT(1, info.has_vlan);
    TEST_ASSERT_EQUAL_UINT16(100u, info.vlan_tci);
    TEST_ASSERT_EQUAL_INT(LAYER_VLAN, info.outer_layer);
    TEST_ASSERT_EQUAL_UINT16(0x0800u, info.ether_type);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)info.payload_len);

    len = build_arp(frame);
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, len, &info));
    TEST_ASSERT_EQUAL_INT(LAYER_ARP, info.outer_layer);
    TEST_ASSERT_EQUAL_INT(1, info.has_arp);
    TEST_ASSERT_EQUAL_UINT16(1u, info.arp_op);
    TEST_ASSERT_EQUAL_UINT32(0xC0A80001u, info.arp_spa);
    TEST_ASSERT_EQUAL_UINT32(0xC0A80002u, info.arp_tpa);

    len = build_icmp(frame);
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, len, &info));
    TEST_ASSERT_EQUAL_INT(LAYER_ICMP, info.l4_layer);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)info.payload_len);
    TEST_ASSERT_EQUAL_INT(0, info.bad_l4_checksum); /* ICMP has no pseudo-header */
}

static void test_unsupported_and_truncated(void)
{
    uint8_t frame[128];
    packet_info info;

    (void)build_udp(frame, 0, 0, 0);
    ethsim_write_be16(frame + 16u, 60u); /* claims more bytes than captured */
    TEST_ASSERT_EQUAL_INT(PKT_ERR_TRUNCATED, packet_parse(frame, 46u, &info));
    TEST_ASSERT_EQUAL_INT(1, info.truncated);
    TEST_ASSERT_EQUAL_UINT16(60u, info.ip_total_len);

    (void)build_udp(frame, 0, 0, 0);
    frame[14] = 0x65u; /* IP version 6 in an IPv4 decoder */
    TEST_ASSERT_EQUAL_INT(PKT_ERR_UNSUPPORTED,
                          packet_parse(frame, 46u, &info));
    TEST_ASSERT_EQUAL_STRING("unsupported",
                             packet_status_string(PKT_ERR_UNSUPPORTED));

    memset(frame, 0, sizeof(frame));
    frame[12] = 0x88u;
    frame[13] = 0xB5u;
    TEST_ASSERT_EQUAL_INT(PKT_OK, packet_parse(frame, 20u, &info));
    TEST_ASSERT_EQUAL_INT(LAYER_ETHERNET, info.outer_layer);
    TEST_ASSERT_EQUAL_UINT16(0x88B5u, info.ether_type);
    TEST_ASSERT_EQUAL_INT(0, info.has_ip);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bad_args_and_short_frame);
    RUN_TEST(test_udp_parse_and_string_helpers);
    RUN_TEST(test_checksum_anomalies);
    RUN_TEST(test_tcp_with_header_options);
    RUN_TEST(test_vlan_arp_and_icmp);
    RUN_TEST(test_unsupported_and_truncated);
    return UNITY_END();
}
