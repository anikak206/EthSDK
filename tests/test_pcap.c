/* Unit tests for the classic-pcap reader (both byte orders and error paths). */
#include <string.h>
#include "unity.h"
#include "pcap_reader.h"

static const uint8_t frame14[14] = {
    0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x02,
    0x08, 0x00
};

static void put16(uint8_t *p, uint16_t value, int big)
{
    if (big) {
        p[0] = (uint8_t)(value >> 8);
        p[1] = (uint8_t)value;
    } else {
        p[0] = (uint8_t)value;
        p[1] = (uint8_t)(value >> 8);
    }
}

static void put32(uint8_t *p, uint32_t value, int big)
{
    if (big) {
        p[0] = (uint8_t)(value >> 24);
        p[1] = (uint8_t)(value >> 16);
        p[2] = (uint8_t)(value >> 8);
        p[3] = (uint8_t)value;
    } else {
        p[0] = (uint8_t)value;
        p[1] = (uint8_t)(value >> 8);
        p[2] = (uint8_t)(value >> 16);
        p[3] = (uint8_t)(value >> 24);
    }
}

static void write_global(FILE *fp, int big, uint32_t link_type, int good_magic)
{
    uint8_t header[24];
    const uint8_t little[4] = { 0xD4u, 0xC3u, 0xB2u, 0xA1u };
    const uint8_t big_end[4] = { 0xA1u, 0xB2u, 0xC3u, 0xD4u };

    memset(header, 0, sizeof(header));
    if (good_magic) {
        memcpy(header, big ? big_end : little, 4u);
    } else {
        memcpy(header, "BAD!", 4u);
    }
    put16(header + 4u, 2u, big);
    put16(header + 6u, 4u, big);
    put32(header + 16u, 2048u, big);
    put32(header + 20u, link_type, big);
    (void)fwrite(header, 1u, sizeof(header), fp);
}

static void write_record(FILE *fp, int big, uint32_t sec, uint32_t frac,
                         uint32_t incl, uint32_t orig, const uint8_t *data)
{
    uint8_t header[16];

    put32(header, sec, big);
    put32(header + 4u, frac, big);
    put32(header + 8u, incl, big);
    put32(header + 12u, orig, big);
    (void)fwrite(header, 1u, sizeof(header), fp);
    if (incl != 0u) {
        (void)fwrite(data, 1u, incl, fp);
    }
}

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_little_endian_two_records(void)
{
    pcap_reader reader;
    pcap_record record;
    uint8_t buffer[PCAP_MAX_PACKET];
    FILE *fp = tmpfile();

    TEST_ASSERT_NOT_NULL(fp);
    write_global(fp, 0, 1u, 1);
    write_record(fp, 0, 10u, 20u, 14u, 14u, frame14);
    write_record(fp, 0, 11u, 30u, 14u, 60u, frame14);
    rewind(fp);

    TEST_ASSERT_EQUAL_INT(0, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_INT(0, reader.big_endian);
    TEST_ASSERT_EQUAL_INT(0, reader.nanoseconds);
    TEST_ASSERT_EQUAL_UINT32(2u, reader.version_major);
    TEST_ASSERT_EQUAL_UINT32(4u, reader.version_minor);
    TEST_ASSERT_EQUAL_UINT32(2048u, reader.snaplen);
    TEST_ASSERT_EQUAL_UINT32(1u, reader.link_type);

    TEST_ASSERT_EQUAL_INT(1, pcap_next(&reader, &record, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL_UINT32(10u, record.ts_sec);
    TEST_ASSERT_EQUAL_UINT32(20u, record.ts_fraction);
    TEST_ASSERT_EQUAL_UINT32(14u, record.incl_len);
    TEST_ASSERT_EQUAL_UINT32(14u, record.orig_len);
    TEST_ASSERT_EQUAL_MEMORY(frame14, buffer, sizeof(frame14));

    TEST_ASSERT_EQUAL_INT(1, pcap_next(&reader, &record, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL_UINT32(60u, record.orig_len);
    TEST_ASSERT_EQUAL_UINT64(2u, reader.packets_read);
    TEST_ASSERT_EQUAL_INT(0, pcap_next(&reader, &record, buffer, sizeof(buffer)));
    pcap_close(&reader);
}

static void test_big_endian_header(void)
{
    pcap_reader reader;
    pcap_record record;
    uint8_t buffer[PCAP_MAX_PACKET];
    FILE *fp = tmpfile();

    TEST_ASSERT_NOT_NULL(fp);
    write_global(fp, 1, 1u, 1);
    write_record(fp, 1, 0x01020304u, 0x05060708u, 14u, 14u, frame14);
    rewind(fp);

    TEST_ASSERT_EQUAL_INT(0, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_INT(1, reader.big_endian);
    TEST_ASSERT_EQUAL_UINT32(2048u, reader.snaplen);
    TEST_ASSERT_EQUAL_INT(1, pcap_next(&reader, &record, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL_UINT32(0x01020304u, record.ts_sec);
    TEST_ASSERT_EQUAL_UINT32(0x05060708u, record.ts_fraction);
    TEST_ASSERT_EQUAL_MEMORY(frame14, buffer, sizeof(frame14));
    pcap_close(&reader);
}

static void test_header_errors(void)
{
    pcap_reader reader;
    FILE *fp = tmpfile();

    TEST_ASSERT_NOT_NULL(fp);
    write_global(fp, 0, 1u, 0);
    rewind(fp);
    TEST_ASSERT_EQUAL_INT(-1, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_STRING("unrecognised pcap magic", pcap_last_error(&reader));
    (void)fclose(fp); /* stream ownership stays with the caller on failure */

    fp = tmpfile();
    TEST_ASSERT_NOT_NULL(fp);
    write_global(fp, 0, 113u, 1);
    rewind(fp);
    TEST_ASSERT_EQUAL_INT(-1, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_STRING("unsupported link type (expected Ethernet)",
                             pcap_last_error(&reader));
    (void)fclose(fp);

    fp = tmpfile();
    TEST_ASSERT_NOT_NULL(fp);
    (void)fwrite("short", 1u, 5u, fp);
    rewind(fp);
    TEST_ASSERT_EQUAL_INT(-1, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_STRING("short pcap global header", pcap_last_error(&reader));
    /* NULL reader must be rejected while fp is still open; GCC 14 correctly
     * diagnoses a use-after-free if this call is made after fclose(). */
    TEST_ASSERT_EQUAL_INT(-1, pcap_open_stream(NULL, fp));
    (void)fclose(fp);

    TEST_ASSERT_EQUAL_STRING("no error", pcap_last_error(NULL));
    TEST_ASSERT_EQUAL_INT(-1, pcap_open(&reader, "does-not-exist.pcap"));
}

static void test_record_errors(void)
{
    pcap_reader reader;
    pcap_record record;
    uint8_t small[8];
    FILE *fp = tmpfile();

    TEST_ASSERT_NOT_NULL(fp);
    write_global(fp, 0, 1u, 1);
    write_record(fp, 0, 1u, 2u, 14u, 14u, frame14);
    rewind(fp);
    TEST_ASSERT_EQUAL_INT(0, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_INT(-1, pcap_next(&reader, &record, small, sizeof(small)));
    TEST_ASSERT_EQUAL_STRING("pcap record exceeds caller buffer",
                             pcap_last_error(&reader));
    pcap_close(&reader);

    fp = tmpfile();
    TEST_ASSERT_NOT_NULL(fp);
    write_global(fp, 0, 1u, 1);
    (void)fwrite("12345678", 1u, 8u, fp); /* half a record header */
    rewind(fp);
    TEST_ASSERT_EQUAL_INT(0, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_INT(-1, pcap_next(&reader, &record, small, sizeof(small)));
    TEST_ASSERT_EQUAL_STRING("short pcap record header", pcap_last_error(&reader));
    pcap_close(&reader);

    fp = tmpfile();
    TEST_ASSERT_NOT_NULL(fp);
    write_global(fp, 0, 1u, 1);
    write_record(fp, 0, 1u, 2u, 14u, 14u, frame14);
    rewind(fp);
    TEST_ASSERT_EQUAL_INT(0, pcap_open_stream(&reader, fp));
    TEST_ASSERT_EQUAL_INT(-1, pcap_next(&reader, NULL, small, sizeof(small)));
    pcap_close(&reader);
    pcap_close(NULL);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_little_endian_two_records);
    RUN_TEST(test_big_endian_header);
    RUN_TEST(test_header_errors);
    RUN_TEST(test_record_errors);
    return UNITY_END();
}
