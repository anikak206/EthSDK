/* Unit tests for per-flow statistics and anomaly heuristics. */
#include <string.h>
#include "unity.h"
#include "flow_stats.h"

static packet_info make_tcp(uint32_t src, uint32_t dst, uint16_t sport,
                            uint16_t dport, uint32_t seq, uint32_t ack,
                            uint8_t flags, size_t payload_len)
{
    packet_info info;

    memset(&info, 0, sizeof(info));
    info.frame_len = 54u + payload_len;
    info.has_ip = 1;
    info.src_ip = src;
    info.dst_ip = dst;
    info.ip_proto = 6u;
    info.has_l4 = 1;
    info.l4_layer = LAYER_TCP;
    info.src_port = sport;
    info.dst_port = dport;
    info.tcp_seq = seq;
    info.tcp_ack = ack;
    info.tcp_flags = flags;
    info.payload_len = payload_len;
    return info;
}

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_init_and_aggregate_counters(void)
{
    flow_table table;
    packet_info info;

    flow_table_init(&table);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)table.flow_count);
    TEST_ASSERT_EQUAL_UINT64(0u, table.total_packets);
    TEST_ASSERT_EQUAL_INT(-1, flow_observe(NULL, &info));
    TEST_ASSERT_EQUAL_INT(-1, flow_observe(&table, NULL));
    flow_report(NULL, stdout);
    flow_report(&table, NULL);

    memset(&info, 0, sizeof(info));
    info.frame_len = 42u;
    info.has_arp = 1;
    info.truncated = 1;
    info.bad_ip_checksum = 1;
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));

    memset(&info, 0, sizeof(info));
    info.frame_len = 50u;
    info.has_ip = 1;
    info.ip_proto = 1u;
    info.l4_layer = LAYER_ICMP;
    info.has_vlan = 1;
    info.bad_l4_checksum = 1;
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));

    TEST_ASSERT_EQUAL_UINT64(2u, table.total_packets);
    TEST_ASSERT_EQUAL_UINT64(92u, table.total_bytes);
    TEST_ASSERT_EQUAL_UINT64(1u, table.truncated_frames);
    TEST_ASSERT_EQUAL_UINT64(1u, table.bad_ip_checksums);
    TEST_ASSERT_EQUAL_UINT64(1u, table.bad_l4_checksums);
    TEST_ASSERT_EQUAL_UINT64(1u, table.arp_packets);
    TEST_ASSERT_EQUAL_UINT64(1u, table.icmp_packets);
    TEST_ASSERT_EQUAL_UINT64(1u, table.vlan_frames);
    /* ICMP has no ports but still forms a directional IP flow. */
    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)table.flow_count);
    TEST_ASSERT_EQUAL_UINT8(1u, table.flows[0].key.proto);
}

static void test_tcp_flow_and_anomalies(void)
{
    flow_table table;
    packet_info info;
    const flow_entry *entry;

    flow_table_init(&table);
    info = make_tcp(0xC0A80001u, 0xC0A80002u, 1234u, 80u,
                    100u, 0u, TCP_SYN, 0u);
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));
    info = make_tcp(0xC0A80002u, 0xC0A80001u, 80u, 1234u,
                    500u, 101u, TCP_SYN | TCP_ACK, 0u);
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));
    info = make_tcp(0xC0A80001u, 0xC0A80002u, 1234u, 80u,
                    101u, 101u, TCP_ACK, 0u);
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info)); /* duplicate ACK */
    info = make_tcp(0xC0A80001u, 0xC0A80002u, 1234u, 80u,
                    101u, 101u, TCP_ACK, 4u);
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));
    info = make_tcp(0xC0A80001u, 0xC0A80002u, 1234u, 80u,
                    95u, 105u, TCP_ACK, 3u);
    info.bad_l4_checksum = 1;
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)table.flow_count);
    entry = &table.flows[0];
    TEST_ASSERT_EQUAL_UINT64(5u, entry->packets);
    TEST_ASSERT_EQUAL_UINT32(1u, entry->syn_count);
    TEST_ASSERT_EQUAL_UINT32(4u, entry->ack_count);
    TEST_ASSERT_EQUAL_UINT32(1u, entry->dup_acks);
    TEST_ASSERT_EQUAL_UINT32(1u, entry->out_of_order);
    TEST_ASSERT_EQUAL_UINT32(1u, entry->bad_checksums);
    TEST_ASSERT_EQUAL_UINT32(95u, entry->last_seq);
    /* Only pure ACKs update the duplicate-ACK baseline. */
    TEST_ASSERT_EQUAL_UINT32(101u, entry->last_ack);
    TEST_ASSERT_EQUAL_UINT32(1u, entry->have_seq);

    entry = &table.flows[1];
    TEST_ASSERT_EQUAL_UINT16(80u, entry->key.src_port);
    /* SYN-ACK is not counted as a fresh SYN (no handshake initiation). */
    TEST_ASSERT_EQUAL_UINT32(0u, entry->syn_count);
    TEST_ASSERT_EQUAL_UINT32(0u, entry->dup_acks);
}

static void test_table_overflow(void)
{
    flow_table table;
    packet_info info;
    uint32_t i;

    flow_table_init(&table);
    for (i = 0u; i < FLOW_TABLE_SIZE; ++i) {
        info = make_tcp(0xC0A80001u, 0xC0A80002u, 1000u + (uint16_t)i,
                        80u, i, 0u, TCP_ACK, 0u);
        TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));
    }
    info = make_tcp(0xC0A80001u, 0xC0A80002u, 9999u, 80u,
                    0u, 0u, TCP_ACK, 0u);
    TEST_ASSERT_EQUAL_INT(0, flow_observe(&table, &info));
    TEST_ASSERT_EQUAL_UINT32(FLOW_TABLE_SIZE, (uint32_t)table.flow_count);
    TEST_ASSERT_EQUAL_UINT64(1u, table.table_overflow);
    TEST_ASSERT_EQUAL_UINT64(FLOW_TABLE_SIZE + 1u, table.total_packets);
}

static void test_report_output(void)
{
    flow_table table;
    packet_info info;
    FILE *fp = tmpfile();
    char text[1024];
    size_t got;

    TEST_ASSERT_NOT_NULL(fp);
    flow_table_init(&table);
    info = make_tcp(0xC0A80001u, 0xC0A80002u, 1234u, 80u,
                    1u, 1u, TCP_ACK, 0u);
    (void)flow_observe(&table, &info);
    flow_report(&table, fp);
    rewind(fp);
    got = fread(text, 1u, sizeof(text) - 1u, fp);
    text[got] = '\0';
    TEST_ASSERT_TRUE(strstr(text, "EthSDK-Lab analyzer report") != NULL);
    TEST_ASSERT_TRUE(strstr(text, "frames=1 ") != NULL);
    TEST_ASSERT_TRUE(strstr(text, "192.168.0.1:1234 -> 192.168.0.2:80") != NULL);
    (void)fclose(fp);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_and_aggregate_counters);
    RUN_TEST(test_tcp_flow_and_anomalies);
    RUN_TEST(test_table_overflow);
    RUN_TEST(test_report_output);
    return UNITY_END();
}
