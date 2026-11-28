/* pcap_reader.h - minimal classic-pcap reader (no libpcap dependency).
 *
 * Supports the two classic magic values, including nanosecond-resolution
 * variants, on both little- and big-endian hosts. Only Ethernet link type 1
 * is accepted, which is what our analyzer understands.
 */
#ifndef ETHSDK_PCAP_READER_H
#define ETHSDK_PCAP_READER_H

#include <stdio.h>
#include <stdint.h>

#define PCAP_MAX_PACKET 2048u

typedef struct {
    uint32_t ts_sec;
    uint32_t ts_fraction; /* microseconds or nanoseconds, per file magic */
    uint32_t incl_len;
    uint32_t orig_len;
} pcap_record;

typedef struct {
    FILE *fp;
    int owns_file;
    int big_endian;
    int nanoseconds;
    uint32_t link_type;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t snaplen;
    uint64_t packets_read;
    char error[128];
} pcap_reader;

/* pcap_open_stream takes ownership of fp on success; on failure the caller
 * still owns it. pcap_open opens a path and always owns the stream. */
int pcap_open_stream(pcap_reader *reader, FILE *fp);
int pcap_open(pcap_reader *reader, const char *path);
/* Returns 1 for a record, 0 for EOF, -1 on error (see reader->error). */
int pcap_next(pcap_reader *reader, pcap_record *record,
              uint8_t *buffer, size_t capacity);
void pcap_close(pcap_reader *reader);
const char *pcap_last_error(const pcap_reader *reader);

#endif /* ETHSDK_PCAP_READER_H */
