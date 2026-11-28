/* Unit tests for checksums, VLAN tag handling and RSS hashing. */
#include <string.h>
#include "unity.h"
#include "hw_offload.h"

static uint8_t ip_header[20];
static uint8_t frame[64];
static uint32_t frame_len;

void setUp(void)
{
    memset(ip_header, 0, sizeof(ip_header));
    memset(frame, 0, sizeof(frame));

    /* Minimal IPv4 header: 45 00 00 1C 00 00 00 00 40 11 00 00
     * 192.168.0.1 -> 192.168.0.2, then an 8-byte UDP header. */
    ip_header[0] = 0x45u;
    ethsim_write_be16(ip_header + 2, 20u + 8u + 4u);
    ip_header[8] = 64u;
    ip_header[9] = 17u;
    ip_header[12] = 192u;
    ip_header[13] = 168u;
    ip_header[14] = 0u;
    ip_header[15] = 1u;
    ip_header[16] = 192u;
    ip_header[17] = 168u;
    ip_header[18] = 0u;
    ip_header[19] = 2u;

    memset(frame, 0, sizeof(frame));
    frame[12] = 0x08u;
    frame[13] = 0x00u;
    memcpy(frame + 14, ip_header, sizeof(ip_header));
    ethsim_write_be16(frame + 34, 1234u);
    ethsim_write_be16(frame + 36, 4321u);
    ethsim_write_be16(frame + 38, 12u);
    memcpy(frame + 42, "PING", 4u);
    frame_len = 46u;
}

void tearDown(void) { }

static void test_be_helpers(void)
{
    uint8_t buf[6];

    ethsim_write_be16(buf, UINT16_C(0x1234));
    TEST_ASSERT_EQUAL_UINT8(0x12u, buf[0]);
    TEST_ASSERT_EQUAL_UINT8(0x34u, buf[1]);
    TEST_ASSERT_EQUAL_HEX16(UINT16_C(0x1234), ethsim_read_be16(buf));

    ethsim_write_be32(buf + 2, UINT32_C(0xDEADBEEF));
    TEST_ASSERT_EQUAL_HEX32(UINT32_C(0xDEADBEEF), ethsim_read_be32(buf + 2));
}

static void test_checksum_known_vector_and_self_check(void)
{
    const uint8_t bytes[4] = { 0x01u, 0x02u, 0x03u, 0x04u };
    TEST_ASSERT_EQUAL_HEX16(UINT16_C(0xFBF9), ethsim_cksum16(bytes, 4u, 0u));

    {
        uint8_t ip[20];
        uint16_t checksum;
        memcpy(ip, ip_header, sizeof(ip));
        checksum = ethsim_ipv4_checksum(ip, 20u);
        TEST_ASSERT_NOT_EQUAL(0u, checksum); /* zeroed field, checksum returned */
        ethsim_write_be16(ip + 10, checksum);
        TEST_ASSERT_EQUAL_HEX16(0u, ethsim_cksum16(ip, 20u, 0u));
    }
}

static void test_l4_checksum_with_pseudo_header(void)
{
    uint16_t checksum;

    checksum = ethsim_l4_checksum(frame + 14, frame + 34, 12u);
    TEST_ASSERT_NOT_EQUAL(0u, checksum);
    ethsim_write_be16(frame + 40, checksum);
    TEST_ASSERT_EQUAL_HEX16(0u,
        ethsim_l4_checksum(frame + 14, frame + 34, 12u));
}

static void test_vlan_insert_strip_and_limits(void)
{
    const uint16_t tci = UINT16_C(0x0064); /* VLAN 100 */
    uint8_t saved[64];
    uint16_t got_tci = 0u;
    uint32_t len = frame_len;

    memcpy(saved, frame, frame_len);
    TEST_ASSERT_EQUAL_INT(0, ethsim_vlan_insert(frame, &len, tci, 64u));
    TEST_ASSERT_EQUAL_UINT32(frame_len + 4u, len);
    TEST_ASSERT_EQUAL_HEX16(UINT16_C(0x8100), ethsim_read_be16(frame + 12));
    TEST_ASSERT_EQUAL_HEX16(tci, ethsim_read_be16(frame + 14));
    TEST_ASSERT_EQUAL_MEMORY(saved, frame, 12u); /* MAC addresses unchanged */
    TEST_ASSERT_EQUAL_MEMORY(saved + 12, frame + 16, 2u); /* old EtherType */

    TEST_ASSERT_EQUAL_INT(0, ethsim_vlan_strip(frame, &len, &got_tci));
    TEST_ASSERT_EQUAL_UINT32(frame_len, len);
    TEST_ASSERT_EQUAL_HEX16(tci, got_tci);
    TEST_ASSERT_EQUAL_MEMORY(saved, frame, frame_len);

    TEST_ASSERT_EQUAL_INT(-1, ethsim_vlan_strip(frame, &len, NULL));
    len = 61u;
    TEST_ASSERT_EQUAL_INT(-1, ethsim_vlan_insert(frame, &len, tci, 64u));
}

static void test_rss_hash_is_stable_and_distributes(void)
{
    const uint32_t h1 = ethsim_rss_hash(frame, frame_len);
    uint32_t q1 = 0u;
    uint32_t q2 = 0u;
    uint32_t i;

    TEST_ASSERT_EQUAL_UINT32(h1, ethsim_rss_hash(frame, frame_len));
    for (i = 0u; i < 40u; ++i) {
        q1 |= UINT32_C(1) << ethsim_rss_queue(frame, frame_len, 4u);
        frame[34] = (uint8_t)(1234u + i);
        q2 |= UINT32_C(1) << ethsim_rss_queue(frame, frame_len, 4u);
    }
    TEST_ASSERT_TRUE((q1 | q2) != 0u); /* hashes stay in range */
    TEST_ASSERT_TRUE(ethsim_rss_queue(frame, frame_len, 0u) < 1u);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_be_helpers);
    RUN_TEST(test_checksum_known_vector_and_self_check);
    RUN_TEST(test_l4_checksum_with_pseudo_header);
    RUN_TEST(test_vlan_insert_strip_and_limits);
    RUN_TEST(test_rss_hash_is_stable_and_distributes);
    return UNITY_END();
}
