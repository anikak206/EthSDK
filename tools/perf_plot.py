#!/usr/bin/env python3
"""Render matplotlib PNGs from docs/perf/results.csv.

Reads the medians produced by perf_harness.py; it never invents or interpolates
measurements. Requires matplotlib (Agg backend, so it works headless).
"""
from __future__ import annotations

import argparse
import csv
import sys
from pathlib import Path
from typing import Dict, List, Sequence

ROOT = Path(__file__).resolve().parents[1]

try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
except ImportError as exc:  # pragma: no cover - environment dependent
    print(f"perf_plot: matplotlib is required ({exc})", file=sys.stderr)
    raise SystemExit(2)


def load_rows(csv_path: Path) -> List[Dict[str, str]]:
    if not csv_path.is_file():
        raise SystemExit(f"perf_plot: missing {csv_path}; run perf_harness.py first")
    with csv_path.open(newline="", encoding="utf-8") as handle:
        return list(csv.DictReader(handle))


def in_group(row: Dict[str, str], group: str) -> bool:
    return group in [part.strip() for part in row["groups"].split(",")]


def finish(fig, axes: Sequence, title: str, out_path: Path) -> None:
    fig.suptitle(title)
    fig.tight_layout()
    fig.savefig(out_path, dpi=150)
    plt.close(fig)
    print(f"perf_plot: wrote {out_path.name}")


def annotate_bars(ax, bars, values: List[float]) -> None:
    top = max(values) if values else 0.0
    ax.set_ylim(0.0, top * 1.18 if top > 0.0 else 1.0)
    for bar, value in zip(bars, values):
        ax.text(bar.get_x() + bar.get_width() / 2.0, bar.get_height(),
                f"{value:,.0f}", ha="center", va="bottom", fontsize=8)


def latency_panel(ax, labels: List[str], p50: List[float], p99: List[float]) -> None:
    positions = list(range(len(labels)))
    ax.plot(positions, p50, marker="o", label="p50")
    ax.plot(positions, p99, marker="s", label="p99")
    ax.set_xticks(positions, labels)
    ax.set_ylabel("ns per batch")
    ax.grid(axis="y", alpha=0.3)
    ax.legend(fontsize=8)


def plot_mode(rows: List[Dict[str, str]], out_dir: Path) -> None:
    selected = sorted((row for row in rows if in_group(row, "mode")),
                      key=lambda row: row["mode"])
    if not selected:
        return
    labels = [row["mode"] for row in selected]
    pps = [float(row["pps_median"]) for row in selected]
    fig, axes = plt.subplots(1, 2, figsize=(11, 4))
    bars = axes[0].bar(labels, pps, color=["#3b82f6", "#f59e0b"])
    axes[0].set_ylabel("frames per second")
    axes[0].set_title("Throughput")
    annotate_bars(axes[0], bars, pps)
    latency_panel(axes[1], labels,
                  [float(row["p50_ns_median"]) for row in selected],
                  [float(row["p99_ns_median"]) for row in selected])
    axes[1].set_title("Batch latency")
    finish(fig, axes, "Polling vs interrupt (ring 64, immediate IRQ)",
           out_dir / "mode_pps.png")


def plot_ring(rows: List[Dict[str, str]], out_dir: Path) -> None:
    selected = sorted((row for row in rows if in_group(row, "ring")),
                      key=lambda row: int(row["ring_entries"]))
    if not selected:
        return
    labels = [f"{row['ring_entries']} entries" for row in selected]
    pps = [float(row["pps_median"]) for row in selected]
    fig, axes = plt.subplots(1, 2, figsize=(11, 4))
    axes[0].plot(labels, pps, marker="o", color="#2563eb")
    axes[0].set_ylabel("frames per second")
    axes[0].set_title("Throughput")
    axes[0].grid(axis="y", alpha=0.3)
    for label, value in zip(labels, pps):
        axes[0].annotate(f"{value:,.0f}", (label, value), textcoords="offset points",
                         xytext=(0, 6), ha="center", fontsize=8)
    latency_panel(axes[1], labels,
                  [float(row["p50_ns_median"]) for row in selected],
                  [float(row["p99_ns_median"]) for row in selected])
    axes[1].set_title("Batch latency")
    finish(fig, axes, "Ring size sweep (polling)", out_dir / "ring_size.png")


def plot_coalescing(rows: List[Dict[str, str]], out_dir: Path) -> None:
    selected = sorted(
        (row for row in rows if in_group(row, "coalescing")),
        key=lambda row: (int(row["coalesce_us"]), int(row["coalesce_pkts"])),
    )
    if not selected:
        return
    labels = [f"{row['coalesce_pkts']}p/{row['coalesce_us']}us" for row in selected]
    pps = [float(row["pps_median"]) for row in selected]
    fig, axes = plt.subplots(1, 2, figsize=(11, 4))
    bars = axes[0].bar(labels, pps, color="#7c3aed")
    axes[0].set_ylabel("frames per second")
    axes[0].set_title("Throughput")
    annotate_bars(axes[0], bars, pps)
    latency_panel(axes[1], labels,
                  [float(row["p50_ns_median"]) for row in selected],
                  [float(row["p99_ns_median"]) for row in selected])
    axes[1].set_title("Batch latency")
    finish(fig, axes, "Interrupt coalescing sweep (ring 64)",
           out_dir / "coalescing.png")


def plot_rss(rows: List[Dict[str, str]], out_dir: Path) -> None:
    selected = sorted((row for row in rows if in_group(row, "rss")),
                      key=lambda row: int(row["queues"]))
    if not selected:
        return
    labels = [f"{row['queues']} queue(s)" for row in selected]
    pps = [float(row["pps_median"]) for row in selected]
    fig, axes = plt.subplots(1, 2, figsize=(11, 4))
    bars = axes[0].bar(labels, pps, color="#059669")
    axes[0].set_ylabel("frames per second")
    axes[0].set_title("Throughput")
    annotate_bars(axes[0], bars, pps)
    latency_panel(axes[1], labels,
                  [float(row["p50_ns_median"]) for row in selected],
                  [float(row["p99_ns_median"]) for row in selected])
    axes[1].set_title("Batch latency")
    finish(fig, axes, "RSS queue sweep (4pkt/100us coalescing)",
           out_dir / "rss_queues.png")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", default=str(ROOT / "docs" / "perf" / "results.csv"))
    parser.add_argument("--out-dir", default=str(ROOT / "docs" / "perf"))
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    csv_path = Path(args.csv).resolve()
    out_dir = Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    rows = load_rows(csv_path)
    plot_mode(rows, out_dir)
    plot_ring(rows, out_dir)
    plot_coalescing(rows, out_dir)
    plot_rss(rows, out_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
