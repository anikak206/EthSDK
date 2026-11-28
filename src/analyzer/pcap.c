/* pcap.c - classic pcap file reader with explicit byte-order decoding. */
#include <stdio.h>
#include <string.h>
#include "pcap_reader.h"

static uint32_t read_u32(const uint8_t *p, int big_endian)
{
    if (big_endian) {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
               ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    }
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t read_u16(const uint8_t *p, int big_endian)
{
    if (big_endian) {
        return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
    }
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void set_error(pcap_reader *reader, const char *message)
{
    (void)snprintf(reader->error, sizeof(reader->error), "%s", message);
}

int pcap_open_stream(pcap_reader *reader, FILE *fp)
{
    uint8_t header[24];

    if (reader == NULL || fp == NULL) {
        return -1;
    }
    memset(reader, 0, sizeof(*reader));
    reader->fp = fp;
    reader->owns_file = 1;

    if (fread(header, 1, sizeof(header), fp) != sizeof(header)) {
        set_error(reader, "short pcap global header");
        return -1;
    }

    /* Classic magic: a1b2c3d4 (us) or a1b23c4d (ns), either byte order. */
    if (header[0] == 0xD4u && header[1] == 0xC3u &&
        header[2] == 0xB2u && header[3] == 0xA1u) {
        reader->big_endian = 0;
    } else if (header[0] == 0xA1u && header[1] == 0xB2u &&
               header[2] == 0xC3u && header[3] == 0xD4u) {
        reader->big_endian = 1;
    } else if (header[0] == 0x4Du && header[1] == 0x3Cu &&
               header[2] == 0xB2u && header[3] == 0xA1u) {
        reader->big_endian = 0;
        reader->nanoseconds = 1;
    } else if (header[0] == 0xA1u && header[1] == 0xB2u &&
               header[2] == 0x3Cu && header[3] == 0x4Du) {
        reader->big_endian = 1;
        reader->nanoseconds = 1;
    } else {
        set_error(reader, "unrecognised pcap magic");
        return -1;
    }

    reader->version_major = read_u16(header + 4, reader->big_endian);
    reader->version_minor = read_u16(header + 6, reader->big_endian);
    reader->snaplen = read_u32(header + 16, reader->big_endian);
    reader->link_type = read_u32(header + 20, reader->big_endian);
    if (reader->version_major != 2u) {
        set_error(reader, "unsupported pcap version");
        return -1;
    }
    if (reader->link_type != 1u) {
        set_error(reader, "unsupported link type (expected Ethernet)");
        return -1;
    }
    return 0;
}

int pcap_open(pcap_reader *reader, const char *path)
{
    FILE *fp;

    if (reader == NULL || path == NULL) {
        return -1;
    }
    fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    if (pcap_open_stream(reader, fp) != 0) {
        fclose(fp);
        reader->owns_file = 0;
        reader->fp = NULL;
        return -1;
    }
    return 0;
}

int pcap_next(pcap_reader *reader, pcap_record *record,
              uint8_t *buffer, size_t capacity)
{
    uint8_t header[16];
    size_t to_read;

    if (reader == NULL || reader->fp == NULL || record == NULL ||
        buffer == NULL) {
        return -1;
    }
    {
        const size_t got = fread(header, 1, sizeof(header), reader->fp);
        if (got == 0u) {
            return 0; /* clean EOF */
        }
        if (got != sizeof(header)) {
            set_error(reader, "short pcap record header");
            return -1;
        }
    }
    if (ferror(reader->fp) != 0) {
        set_error(reader, "pcap read error");
        return -1;
    }

    record->ts_sec = read_u32(header, reader->big_endian);
    record->ts_fraction = read_u32(header + 4, reader->big_endian);
    record->incl_len = read_u32(header + 8, reader->big_endian);
    record->orig_len = read_u32(header + 12, reader->big_endian);

    if (record->incl_len > capacity) {
        set_error(reader, "pcap record exceeds caller buffer");
        return -1;
    }
    to_read = (size_t)record->incl_len;
    if (to_read != 0u && fread(buffer, 1, to_read, reader->fp) != to_read) {
        set_error(reader, "short pcap packet record");
        return -1;
    }
    ++reader->packets_read;
    return 1;
}

void pcap_close(pcap_reader *reader)
{
    if (reader == NULL) {
        return;
    }
    if (reader->owns_file && reader->fp != NULL) {
        (void)fclose(reader->fp);
    }
    reader->fp = NULL;
    reader->owns_file = 0;
}

const char *pcap_last_error(const pcap_reader *reader)
{
    if (reader == NULL || reader->error[0] == '\0') {
        return "no error";
    }
    return reader->error;
}
