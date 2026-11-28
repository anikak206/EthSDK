/* flow.c - per-flow counters and TCP/checksum anomaly heuristics.
 *
 * A flow is directional (src IP/port -> dst IP/port, proto). Direction is kept
 * intentionally: duplicate-ACK and sequence heuristics are per-direction, and
 * collapsing A->B with B->A would hide exactly the behaviour an FAE looks for.
 */
#include <stdio.h>
#include <string.h>
#include "flow_stats.h"

static int key_equal(const flow_key *a, const flow_key *b)
{
    return a->src_ip == b->src_ip && a->dst_ip == b->dst_ip &&
           a->src_port == b->src_port && a->dst_port == b->dst_port &&
           a->proto == b->proto;
}

void flow_table_init(flow_table *table)
{
    if (table == NULL) {
        return;
    }
    memset(table, 0, sizeof(*table));
}

static flow_entry *find_entry(flow_table *table, const flow_key *key)
{
    size_t i;

    for (i = 0u; i < table->flow_count; ++i) {
        if (key_equal(&table->flows[i].key, key)) {
            return &table->flows[i];
        }
    }
    return NULL;
}

int flow_observe(flow_table *table, const packet_info *info)
{
    flow_key key;
    flow_entry *entry;
    int pure_ack;

    if (table == NULL || info == NULL) {
        return -1;
    }

    ++table->total_packets;
    table->total_bytes += (uint64_t)info->frame_len;
    if (info->truncated) {
        ++table->truncated_frames;
    }
    if (info->bad_ip_checksum) {
        ++table->bad_ip_checksums;
    }
    if (info->bad_l4_checksum) {
        ++table->bad_l4_checksums;
    }
    if (info->has_arp) {
        ++table->arp_packets;
    }
    if (info->l4_layer == LAYER_ICMP) {
        ++table->icmp_packets;
    }
    if (info->has_vlan) {
        ++table->vlan_frames;
    }

    if (!info->has_ip) {
        return 0; /* ARP/non-IP frames still count in the aggregates */
    }

    key.src_ip = info->src_ip;
    key.dst_ip = info->dst_ip;
    key.src_port = info->src_port;
    key.dst_port = info->dst_port;
    key.proto = info->ip_proto;

    entry = find_entry(table, &key);
    if (entry == NULL) {
        if (table->flow_count >= FLOW_TABLE_SIZE) {
            ++table->table_overflow; /* aggregates still counted above */
            return 0;
        }
        entry = &table->flows[table->flow_count++];
        entry->key = key;
    }

    ++entry->packets;
    entry->bytes += (uint64_t)info->frame_len;
    if ((info->tcp_flags & TCP_SYN) != 0u &&
        (info->tcp_flags & TCP_ACK) == 0u) {
        ++entry->syn_count;
    }
    if ((info->tcp_flags & TCP_ACK) != 0u) {
        ++entry->ack_count;
    }
    if ((info->tcp_flags & TCP_FIN) != 0u) {
        ++entry->fin_count;
    }
    if ((info->tcp_flags & TCP_RST) != 0u) {
        ++entry->rst_count;
    }
    if (info->bad_ip_checksum || info->bad_l4_checksum) {
        ++entry->bad_checksums;
    }

    if (info->has_l4 && info->l4_layer == LAYER_TCP) {
        /* A SYN starts a new sequence space: do not flag it as out-of-order. */
        if ((info->tcp_flags & TCP_SYN) != 0u) {
            entry->have_seq = 0;
        }
        pure_ack = (info->tcp_flags & TCP_ACK) != 0u &&
                   (info->tcp_flags & (TCP_SYN | TCP_FIN | TCP_RST)) == 0u &&
                   info->payload_len == 0u;
        if (pure_ack) {
            if (entry->have_ack && info->tcp_ack == entry->last_ack) {
                ++entry->dup_acks;
            }
            entry->have_ack = 1;
            entry->last_ack = info->tcp_ack;
        }
        if (entry->have_seq && info->tcp_seq < entry->last_seq &&
            (info->tcp_flags & TCP_SYN) == 0u) {
            ++entry->out_of_order;
        }
        entry->have_seq = 1;
        entry->last_seq = info->tcp_seq;
    }
    return 0;
}

void flow_report(const flow_table *table, FILE *out)
{
    size_t i;
    char src[16];
    char dst[16];

    if (table == NULL || out == NULL) {
        return;
    }
    fprintf(out, "EthSDK-Lab analyzer report\n");
    fprintf(out,
            "frames=%llu bytes=%llu flows=%u truncated=%llu "
            "bad_ip_cksum=%llu bad_l4_cksum=%llu arp=%llu icmp=%llu "
            "vlan=%llu overflow=%llu\n",
            (unsigned long long)table->total_packets,
            (unsigned long long)table->total_bytes,
            (unsigned)table->flow_count,
            (unsigned long long)table->truncated_frames,
            (unsigned long long)table->bad_ip_checksums,
            (unsigned long long)table->bad_l4_checksums,
            (unsigned long long)table->arp_packets,
            (unsigned long long)table->icmp_packets,
            (unsigned long long)table->vlan_frames,
            (unsigned long long)table->table_overflow);

    for (i = 0u; i < table->flow_count; ++i) {
        const flow_entry *entry = &table->flows[i];
        packet_ip_string(entry->key.src_ip, src);
        packet_ip_string(entry->key.dst_ip, dst);
        fprintf(out,
                "[%02u] %s:%u -> %s:%u proto=%u packets=%llu bytes=%llu "
                "syn=%u ack=%u fin=%u rst=%u dup_ack=%u ooo=%u bad_cksum=%u\n",
                (unsigned)i, src, (unsigned)entry->key.src_port, dst,
                (unsigned)entry->key.dst_port, (unsigned)entry->key.proto,
                (unsigned long long)entry->packets,
                (unsigned long long)entry->bytes,
                entry->syn_count, entry->ack_count, entry->fin_count,
                entry->rst_count, entry->dup_acks, entry->out_of_order,
                entry->bad_checksums);
    }
}
