/* flow_stats.h - per-flow counters and TCP/checksum anomaly detection. */
#ifndef ETHSDK_FLOW_STATS_H
#define ETHSDK_FLOW_STATS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "packet.h"

#define FLOW_TABLE_SIZE 64u

typedef struct {
    uint32_t src_ip;
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port;
    uint8_t proto;
} flow_key;

typedef struct {
    flow_key key;
    uint64_t packets;
    uint64_t bytes;
    uint32_t syn_count;
    uint32_t ack_count;
    uint32_t fin_count;
    uint32_t rst_count;
    uint32_t last_seq;
    uint32_t last_ack;
    int have_seq;
    int have_ack;
    uint32_t dup_acks;
    uint32_t out_of_order;
    uint32_t bad_checksums;
} flow_entry;

typedef struct {
    flow_entry flows[FLOW_TABLE_SIZE];
    size_t flow_count;
    uint64_t total_packets;
    uint64_t total_bytes;
    uint64_t truncated_frames;
    uint64_t bad_ip_checksums;
    uint64_t bad_l4_checksums;
    uint64_t arp_packets;
    uint64_t icmp_packets;
    uint64_t vlan_frames;
    uint64_t table_overflow;
} flow_table;

void flow_table_init(flow_table *table);
/* Returns 0 on success, -1 for a bad argument. Frames that overflow the fixed
 * table still contribute to aggregate counters. */
int flow_observe(flow_table *table, const packet_info *info);
void flow_report(const flow_table *table, FILE *out);

#endif /* ETHSDK_FLOW_STATS_H */
