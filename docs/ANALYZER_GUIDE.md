# Packet analyzer guide

The analyzer is a diagnostic tool, not a sniffer framework. It answers "what is
in this capture and which flows look wrong" with one small C11 library and one
CLI, without libpcap.

## Build

```sh
cmake -S . -B build -DETHSDK_BUILD_TESTS=ON
cmake --build build --target pcap_analyzer
```

## Offline capture

```sh
python tools/make_sample_pcap.py build/sample.pcap
./build/pcap_analyzer --verbose build/sample.pcap
```

`--verbose` prints one line per frame with the parsed flow, parser status and
anomaly flags. Without it, only the summary report is printed.

## Live capture (Linux)

```sh
sudo ./build/pcap_analyzer --live eth0 --max 100
```

`--max 0` (the default) captures until SIGINT. Live capture requires root or
`CAP_NET_RAW`; on non-Linux hosts the tool reports that live mode is unavailable
and suggests using a pcap file. The socket is read-only: no promiscuous mode
change and no packet injection.

## Report fields

| Field | Meaning |
|---|---|
| `frames`, `bytes` | captured frames and bytes (uses `incl_len`) |
| `flows` | directional 5-tuple entries in the 64-entry table |
| `truncated` | frames shorter than their own headers claim |
| `bad_ip_cksum` | IPv4 header checksum mismatch |
| `bad_l4_cksum` | TCP/UDP checksum mismatch (UDP checksum 0 is legal) |
| `arp`, `icmp`, `vlan` | protocol/tag occurrence counts |
| `overflow` | distinct flows that did not fit in the table |
| `dup_ack` | ACK-only, empty-payload segment repeating the previous ACK |
| `ooo` | TCP sequence number below the last one seen on that flow |

## Limits

- Only classic pcap is supported (not pcapng), Ethernet link type 1 only.
- IPv4 only; IPv6 frames are counted but not decoded further.
- At most two VLAN tags are parsed.
- TCP sequence comparison is relative within a capture and does not model
  32-bit wraparound or retransmission of a full window.
- L4 checksum verification is skipped for truncated frames and ICMP.
