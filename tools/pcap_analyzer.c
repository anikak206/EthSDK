/* pcap_analyzer.c - CLI that decodes a pcap file or a live AF_PACKET stream. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "packet.h"
#include "pcap_reader.h"
#include "flow_stats.h"
#include "live_capture.h"

typedef struct {
    flow_table table;
    int verbose;
    unsigned frames;
} analyzer_ctx;

static void usage(const char *name)
{
    fprintf(stderr,
            "Usage: %s [--verbose] [--live IFACE] [--max N] FILE\n"
            "  FILE          classic pcap file (Ethernet link type)\n"
            "  --live IFACE  capture from a Linux interface (needs CAP_NET_RAW)\n"
            "  --max N       stop after N live frames (0 = until SIGINT)\n"
            "  --verbose     print one line per decoded frame\n",
            name);
}

static void analyze_frame(const uint8_t *frame, size_t len, void *user)
{
    analyzer_ctx *ctx = (analyzer_ctx *)user;
    packet_info info;
    packet_status status;
    char flow[128];

    status = packet_parse(frame, len, &info);
    ++ctx->frames;
    (void)flow_observe(&ctx->table, &info);
    if (ctx->verbose) {
        packet_flow_string(&info, flow, sizeof(flow));
        printf("#%u %s status=%s trunc=%d bad_ip=%d bad_l4=%d\n",
               ctx->frames, flow, packet_status_string(status),
               info.truncated, info.bad_ip_checksum, info.bad_l4_checksum);
    }
}

static int analyze_file(const char *path, analyzer_ctx *ctx)
{
    pcap_reader reader;
    pcap_record record;
    uint8_t buffer[PCAP_MAX_PACKET];
    int result;

    if (pcap_open(&reader, path) != 0) {
        fprintf(stderr, "pcap: cannot open '%s'\n", path);
        return 1;
    }
    while ((result = pcap_next(&reader, &record, buffer, sizeof(buffer))) == 1) {
        analyze_frame(buffer, (size_t)record.incl_len, ctx);
    }
    if (result < 0) {
        fprintf(stderr, "pcap: %s\n", pcap_last_error(&reader));
    }
    pcap_close(&reader);
    return result < 0 ? 1 : 0;
}

int main(int argc, char **argv)
{
    analyzer_ctx ctx;
    const char *path = NULL;
    const char *iface = NULL;
    unsigned max_packets = 0u;
    int live = 0;
    int arg;
    int rc = 0;

    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        usage(argv[0]);
        return 0;
    }

    memset(&ctx, 0, sizeof(ctx));
    flow_table_init(&ctx.table);

    for (arg = 1; arg < argc; ++arg) {
        if (strcmp(argv[arg], "--verbose") == 0) {
            ctx.verbose = 1;
        } else if (strcmp(argv[arg], "--live") == 0 && arg + 1 < argc) {
            iface = argv[++arg];
            live = 1;
        } else if (strcmp(argv[arg], "--max") == 0 && arg + 1 < argc) {
            max_packets = (unsigned)strtoul(argv[++arg], NULL, 10);
        } else if (argv[arg][0] != '-' && path == NULL) {
            path = argv[arg];
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    if (live) {
        if (!live_capture_available()) {
            fprintf(stderr, "live capture is only available on Linux\n");
            return 2;
        }
        if (live_capture_run(iface, max_packets, analyze_frame, &ctx) != 0) {
            fprintf(stderr, "live capture failed (root/CAP_NET_RAW needed)\n");
            return 1;
        }
    } else {
        if (path == NULL) {
            usage(argv[0]);
            return 2;
        }
        rc = analyze_file(path, &ctx);
    }

    flow_report(&ctx.table, stdout);
    return rc;
}
