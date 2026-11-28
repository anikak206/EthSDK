#!/usr/bin/env python3
"""Minimal ctypes binding for the EthSDK C ABI.

Struct layouts below mirror include/ethsdk.h exactly. Set ETHSDK_LIB to point
at a built shared library, or build with `cmake --build build --target
ethsdk_shared` and let the default path discovery find it.

    python bindings/python/ethsdk_ctypes.py
"""
from __future__ import annotations

import ctypes
import os
from pathlib import Path

OK = 0
ERR_INVALID = -1
ERR_NOT_READY = -2
ERR_NO_RESOURCES = -3
ERR_TIMEOUT = -4


class Config(ctypes.Structure):
    """ethsdk_config - keep field order/types in sync with include/ethsdk.h."""

    _fields_ = [
        ("tx_ring_entries", ctypes.c_uint32),
        ("rx_ring_entries", ctypes.c_uint32),
        ("buffer_size", ctypes.c_uint32),
        ("rx_queues", ctypes.c_uint32),
        ("coalesce_us", ctypes.c_uint32),
        ("coalesce_pkts", ctypes.c_uint32),
        ("checksum_offload", ctypes.c_uint8),
        ("vlan_insert", ctypes.c_uint8),
        ("vlan_strip", ctypes.c_uint8),
        ("loopback", ctypes.c_uint8),
        ("vlan_tci", ctypes.c_uint16),
        ("reserved", ctypes.c_uint16),
    ]


class Stats(ctypes.Structure):
    _fields_ = [(name, ctypes.c_uint64) for name in (
        "tx_packets", "tx_bytes", "rx_packets", "rx_bytes",
        "tx_errors", "rx_errors", "irq_count", "irq_coalesced",
        "rx_dropped",
    )]


class LinkInfo(ctypes.Structure):
    _fields_ = [
        ("state", ctypes.c_int),
        ("speed_mbps", ctypes.c_uint32),
        ("full_duplex", ctypes.c_int),
    ]


_SDK: ctypes.CDLL | None = None


def library_path() -> str:
    env = os.environ.get("ETHSDK_LIB")
    if env:
        return env
    root = Path(__file__).resolve().parents[2]
    for name in ("libethsdk.so", "ethsdk.dll", "libethsdk.dll",
                 "libethsdk.dylib"):
        candidate = root / "build" / name
        if candidate.exists():
            return str(candidate)
    raise FileNotFoundError(
        "EthSDK shared library not found; build target ethsdk_shared or "
        "set ETHSDK_LIB"
    )


def sdk() -> ctypes.CDLL:
    global _SDK
    if _SDK is None:
        lib = ctypes.CDLL(library_path())
        lib.ethsdk_version.argtypes = [ctypes.POINTER(ctypes.c_uint32)] * 4
        lib.ethsdk_version.restype = None
        lib.ethsdk_status_string.argtypes = [ctypes.c_int]
        lib.ethsdk_status_string.restype = ctypes.c_char_p
        lib.ethsdk_default_config.argtypes = [ctypes.POINTER(Config)]
        lib.ethsdk_default_config.restype = ctypes.c_int
        lib.ethsdk_init.argtypes = [ctypes.POINTER(ctypes.c_void_p),
                                    ctypes.POINTER(Config)]
        lib.ethsdk_init.restype = ctypes.c_int
        lib.ethsdk_shutdown.argtypes = [ctypes.c_void_p]
        lib.ethsdk_shutdown.restype = None
        lib.ethsdk_tx.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint8),
                                  ctypes.c_uint32]
        lib.ethsdk_tx.restype = ctypes.c_int
        lib.ethsdk_rx_poll.argtypes = [
            ctypes.c_void_p, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8),
            ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint32),
            ctypes.POINTER(ctypes.c_uint32),
        ]
        lib.ethsdk_rx_poll.restype = ctypes.c_int
        lib.ethsdk_get_stats.argtypes = [ctypes.c_void_p, ctypes.POINTER(Stats)]
        lib.ethsdk_get_stats.restype = ctypes.c_int
        lib.ethsdk_get_link.argtypes = [ctypes.c_void_p,
                                        ctypes.POINTER(LinkInfo)]
        lib.ethsdk_get_link.restype = ctypes.c_int
        lib.ethsdk_sim_set_link.argtypes = [ctypes.c_void_p, ctypes.c_int]
        lib.ethsdk_sim_set_link.restype = ctypes.c_int
        lib.ethsdk_tick.argtypes = [ctypes.c_void_p, ctypes.c_uint64]
        lib.ethsdk_tick.restype = ctypes.c_int
        _SDK = lib
    return _SDK


def version() -> tuple[int, int, int, int]:
    values = [ctypes.c_uint32() for _ in range(4)]
    sdk().ethsdk_version(*(ctypes.byref(v) for v in values))
    return tuple(v.value for v in values)  # type: ignore[return-value]


def default_config() -> Config:
    config = Config()
    status = sdk().ethsdk_default_config(ctypes.byref(config))
    if status != OK:
        raise RuntimeError(f"default_config failed: {status}")
    return config


class EthDevice:
    """RAII-ish Python wrapper around the opaque ethsdk_device handle."""

    def __init__(self, config: Config | None = None) -> None:
        self._lib = sdk()
        cfg = config if config is not None else default_config()
        self._handle = ctypes.c_void_p()
        status = self._lib.ethsdk_init(ctypes.byref(self._handle),
                                       ctypes.byref(cfg))
        if status != OK or not self._handle.value:
            raise RuntimeError(f"ethsdk_init failed: {status}")

    def __enter__(self) -> "EthDevice":
        return self

    def __exit__(self, *_exc: object) -> None:
        self.close()

    def close(self) -> None:
        if self._handle.value:
            self._lib.ethsdk_shutdown(self._handle)
            self._handle = ctypes.c_void_p()

    def tx(self, frame: bytes) -> None:
        buf = (ctypes.c_uint8 * len(frame)).from_buffer_copy(frame)
        status = self._lib.ethsdk_tx(self._handle, buf, len(frame))
        if status != OK:
            raise RuntimeError(f"tx failed: {status}")

    def rx_poll(self, queue: int = 0, cap: int = 2048) -> bytes | None:
        buf = (ctypes.c_uint8 * cap)()
        length = ctypes.c_uint32()
        status_word = ctypes.c_uint32()
        result = self._lib.ethsdk_rx_poll(
            self._handle, queue, buf, cap, ctypes.byref(length),
            ctypes.byref(status_word),
        )
        if result < 0:
            raise RuntimeError(f"rx_poll failed: {result}")
        return bytes(buf[:length.value]) if result else None

    def stats(self) -> dict[str, int]:
        stats = Stats()
        status = self._lib.ethsdk_get_stats(self._handle, ctypes.byref(stats))
        if status != OK:
            raise RuntimeError(f"get_stats failed: {status}")
        return {name: getattr(stats, name) for name, _ in Stats._fields_}

    def link(self) -> dict[str, int]:
        info = LinkInfo()
        status = self._lib.ethsdk_get_link(self._handle, ctypes.byref(info))
        if status != OK:
            raise RuntimeError(f"link_info failed: {status}")
        return {"state": info.state, "speed_mbps": info.speed_mbps,
                "full_duplex": info.full_duplex}

    def set_link(self, up: bool) -> None:
        status = self._lib.ethsdk_sim_set_link(self._handle, int(up))
        if status != OK:
            raise RuntimeError(f"sim_set_link failed: {status}")

    def tick(self, now_us: int) -> None:
        status = self._lib.ethsdk_tick(self._handle, now_us)
        if status != OK:
            raise RuntimeError(f"tick failed: {status}")


def main() -> int:
    cfg = default_config()
    cfg.loopback = 1
    with EthDevice(cfg) as dev:
        dev.set_link(True)
        for seq in range(3):
            frame = bytes([2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
                           0x88, 0xB5, seq]) + bytes(range(16))
            dev.tx(frame)
            echoed = None
            for _ in range(100):
                echoed = dev.rx_poll()
                if echoed is not None:
                    break
            assert echoed == frame, "loopback frame mismatch"
        print("ctypes: version=%d.%d.%d abi=%d" % version())
        print("ctypes: link=%s stats=%s" % (dev.link(), dev.stats()))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
