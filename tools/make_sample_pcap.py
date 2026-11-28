#!/usr/bin/env python3
"""Generate a deterministic classic-pcap fixture for the analyzer demo.

All frames and checksums are built from scratch, so the fixture is reproducible
and does not depend on scapy/libpcap being installed. With --check, the script
also runs the compiled pcap_analyzer and asserts the expected anomaly counts.

    python tools/make_sample_pcap.py sample.pcap
    python tools/make_sample_pcap.py --check ./build/pcap_analyzer sample.pcap
"""
from __future__ import annotations

import argparse
import struct
import subprocess
import sys
from pathlib import Path

MAC_A = bytes.fromhex("020000000001")
MAC_B = bytes.fromhex("020000000002")
BROADCAST = b"\xff" * 6
IP_A = bytes([192, 168, 0, 1])
IP_B = bytes([192, 168, 0, 2])
ETH_IPV4 = b"\x08\x00"
ETH_ARP = b"\x08\x06"

FIN = 0x01
SYN = 0x02
RST = 0x04
ACK = 0x10


def checksum(data: bytes) -> int:
    """RFC 1071 one's-complement checksum over a byte string."""
    if len(data) % 2:
        data += b"\x00"
    total = 0
    for i in range(0, len(data), 2):
        total += (data[i] << 8) | data[i + 1]
    while total > 0xFFFF:
        total = (total & 0xFFFF) + (total >> 16)
    return (~total) & 0xFFFF


def ipv4(proto: int, payload: bytes, *, ident: int = 1,
         corrupt_ip: bool = False, src: bytes = IP_A,
         dst: bytes = IP_B) -> bytes:
    length = 20 + len(payload)
    header = struct.pack("!BBHHHBBH", 0x45, 0, length, ident, 0x4000,
                         64, proto, 0) + src + dst
    value = checksum(header)
    if corrupt_ip:
        value ^= 0x0001
    return header[:10] + struct.pack("!H", value) + header[12:] + payload


def finalize_l4(packet: bytes, checksum_offset: int) -> bytes:
    """Fill a TCP/UDP checksum field using the IPv4 pseudo-header."""
    segment = bytearray(packet[20:])
    segment[checksum_offset:checksum_offset + 2] = b"\x00\x00"
    pseudo = packet[12:20] + bytes([0, packet[9]]) + struct.pack(
        "!H", len(segment))
    value = checksum(pseudo + bytes(segment))
    segment[checksum_offset:checksum_offset + 2] = struct.pack("!H", value)
    return packet[:20] + bytes(segment)


def ethernet(payload: bytes, ether_type: bytes = ETH_IPV4) -> bytes:
    return MAC_B + MAC_A + ether_type + payload


def tcp_frame(sport: int, dport: int, seq: int, ack: int, flags: int,
              payload: bytes = b"", *, ident: int = 1,
              corrupt_ip: bool = False, src: bytes = IP_A,
              dst: bytes = IP_B) -> bytes:
    segment = struct.pack("!HHIIBBHHH", sport, dport, seq, ack,
                          5 << 4, flags, 8192, 0, 0) + payload
    packet = ipv4(6, segment, ident=ident, corrupt_ip=corrupt_ip,
                  src=src, dst=dst)
    return ethernet(finalize_l4(packet, 16))


def udp_frame(sport: int, dport: int, payload: bytes, *, ident: int = 1,
              corrupt_l4: bool = False) -> bytes:
    segment = struct.pack("!HHHH", sport, dport, 8 + len(payload),
                          0) + payload
    packet = finalize_l4(ipv4(17, segment, ident=ident), 6)
    if corrupt_l4:
        # Corrupt a payload byte after calculating the checksum on purpose.
        packet = packet[:29] + bytes([packet[29] ^ 0xFF]) + packet[30:]
    return ethernet(packet)


def icmp_frame() -> bytes:
    segment = struct.pack("!BBHHH", 8, 0, 0, 1, 1) + b"PING"
    value = checksum(segment)
    segment = segment[:2] + struct.pack("!H", value) + segment[4:]
    return ethernet(ipv4(1, segment))


def arp_frame() -> bytes:
    body = struct.pack("!HHBBH", 1, 0x0800, 6, 4, 1)
    body += MAC_A + IP_A + b"\x00" * 6 + IP_B
    return BROADCAST + MAC_A + ETH_ARP + body


def vlan_frame(inner: bytes, tci: int = 100) -> bytes:
    return inner[:12] + b"\x81\x00" + struct.pack("!H", tci) + inner[12:]


def build_frames() -> list[tuple[bytes, int]]:
    """Return (captured_bytes, original_length) pairs in chronological order."""
    frames: list[tuple[bytes, int]] = []

    def add(frame: bytes) -> None:
        frames.append((frame, len(frame)))

    add(arp_frame())

    # Directional TCP flow A:1234 -> B:80 and its SYN-ACK reply.
    add(tcp_frame(1234, 80, 100, 0, SYN))
    add(tcp_frame(80, 1234, 500, 101, SYN | ACK, src=IP_B, dst=IP_A))

    # Three ACKs with the same acknowledgement number: one is a duplicate ACK.
    add(tcp_frame(1234, 80, 101, 101, ACK))
    add(tcp_frame(1234, 80, 101, 101, ACK))

    # A data segment, then an older sequence number on the same flow.
    add(tcp_frame(1234, 80, 101, 101, ACK, b"DATA"))
    add(tcp_frame(1234, 80, 95, 105, ACK, b"OLD"))

    add(udp_frame(50000, 53, b"query"))
    add(icmp_frame())
    add(vlan_frame(udp_frame(50000, 53, b"tagged")))

    # Corrupted IPv4 header checksum on a separate TCP flow.
    add(tcp_frame(9999, 80, 700, 0, ACK, b"x", ident=77, corrupt_ip=True))
    # Corrupted UDP checksum on the original UDP flow.
    add(udp_frame(50000, 53, b"payload", ident=88, corrupt_l4=True))

    # Last frame is captured four bytes short: orig_len records the full size.
    full = udp_frame(50000, 53, b"short", ident=99)
    frames.append((full[:-4], len(full)))
    return frames


def write_pcap(path: Path, frames: list[tuple[bytes, int]]) -> None:
    with path.open("wb") as handle:
        # magic (us), version 2.4, thiszone, sigfigs, snaplen, Ethernet
        handle.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0,
                                 PCAP_SNAPLEN, 1))
        for index, (captured, original) in enumerate(frames):
            handle.write(struct.pack("<IIII", 1_700_000_000 + index,
                                     index * 1000, len(captured), original))
            handle.write(captured)


PCAP_SNAPLEN = 2048

EXPECTED = [
    "frames=13 ",
    "flows=5 ",
    "truncated=1 ",
    "bad_ip_cksum=1 ",
    "bad_l4_cksum=1 ",
    "arp=1 ",
    "icmp=1 ",
    "vlan=1 ",
    "overflow=0",
    "dup_ack=1 ",
    "ooo=1 ",
]


def check(analyzer: str, path: Path) -> int:
    result = subprocess.run([analyzer, str(path)], capture_output=True,
                            text=True, check=True)
    missing = [token for token in EXPECTED if token not in result.stdout]
    if missing:
        print("analyzer output missing: " + ", ".join(missing),
              file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        return 1
    print("sample pcap: analyzer checks passed")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="output .pcap path")
    parser.add_argument("--check", metavar="ANALYZER",
                        help="run this analyzer and assert expected counts")
    args = parser.parse_args()

    args.path.parent.mkdir(parents=True, exist_ok=True)
    frames = build_frames()
    write_pcap(args.path, frames)
    print("wrote %d frames to %s" % (len(frames), args.path))
    if args.check:
        return check(args.check, args.path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
