#!/usr/bin/env python3
"""Run the C perf_bench matrix and write only measured results.

The script discovers the compiled perf_bench, executes every case `repeats`
times, validates each JSON line, and writes:

  docs/perf/raw_runs.json   every individual run (command + JSON + stderr)
  docs/perf/results.csv     medians across repeats
  docs/perf/results.md      human-readable version of the same medians

It then calls tools/perf_plot.py to render PNGs from results.csv. No number in
these files is estimated or hard-coded; everything is read from perf_bench.
"""
from __future__ import annotations

import argparse
import csv
import datetime as dt
import json
import os
import platform
import shlex
import shutil
import statistics
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict, List

ROOT = Path(__file__).resolve().parents[1]

# Every case is a real command-line configuration of perf_bench. `groups`
# tells perf_plot.py which figure(s) the row belongs to. Keep batch below the
# smallest ring (16) so the loopback RX ring cannot overflow mid-batch.
CASES: List[Dict[str, Any]] = [
    {"name": "poll_ring64", "groups": ["mode", "ring"], "mode": "poll",
     "ring": 64, "coalesce_pkts": 1, "coalesce_us": 0, "queues": 1},
    {"name": "irq_immediate", "groups": ["mode"], "mode": "irq",
     "ring": 64, "coalesce_pkts": 1, "coalesce_us": 0, "queues": 1},
    {"name": "poll_ring16", "groups": ["ring"], "mode": "poll",
     "ring": 16, "coalesce_pkts": 1, "coalesce_us": 0, "queues": 1},
    {"name": "poll_ring32", "groups": ["ring"], "mode": "poll",
     "ring": 32, "coalesce_pkts": 1, "coalesce_us": 0, "queues": 1},
    # A 100us budget makes the packet threshold meaningful; with us=0 every
    # event fires immediately regardless of the threshold.
    {"name": "irq_pkts1", "groups": ["coalescing"], "mode": "irq",
     "ring": 64, "coalesce_pkts": 1, "coalesce_us": 100, "queues": 1},
    {"name": "irq_pkts4", "groups": ["coalescing", "rss"], "mode": "irq",
     "ring": 64, "coalesce_pkts": 4, "coalesce_us": 100, "queues": 1},
    {"name": "irq_pkts16", "groups": ["coalescing"], "mode": "irq",
     "ring": 64, "coalesce_pkts": 16, "coalesce_us": 100, "queues": 1},
    {"name": "irq_timer100", "groups": ["coalescing"], "mode": "irq",
     "ring": 64, "coalesce_pkts": 64, "coalesce_us": 100, "queues": 1},
    {"name": "rss_q2", "groups": ["rss"], "mode": "irq",
     "ring": 64, "coalesce_pkts": 4, "coalesce_us": 100, "queues": 2},
    {"name": "rss_q4", "groups": ["rss"], "mode": "irq",
     "ring": 64, "coalesce_pkts": 4, "coalesce_us": 100, "queues": 4},
]

CSV_FIELDS = [
    "case", "groups", "mode", "ring_entries", "frame_size",
    "coalesce_pkts", "coalesce_us", "queues", "frames", "batch", "warmup",
    "repeats", "pps_median", "mbps_median", "p50_ns_median",
    "p99_ns_median", "elapsed_ns_median", "irq_callbacks_median",
]


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bench", help="path to perf_bench (auto-discovered by default)")
    parser.add_argument("--output-dir", default=str(ROOT / "docs" / "perf"),
                        help="directory for raw_runs.json/results.csv/results.md")
    parser.add_argument("--frames", type=int, default=4096,
                        help="measured frames per run (must be divisible by --batch)")
    parser.add_argument("--batch", type=int, default=8,
                        help="frames per timed batch (must be <= 16)")
    parser.add_argument("--warmup", type=int, default=2,
                        help="untimed batches before measurement")
    parser.add_argument("--size", type=int, default=64, help="frame size in bytes")
    parser.add_argument("--repeats", type=int, default=5,
                        help="independent runs per case; medians are reported")
    parser.add_argument("--no-plot", action="store_true",
                        help="skip the matplotlib step (still writes CSV/JSON/MD)")
    return parser.parse_args()


def discover_bench(explicit: str | None) -> Path:
    candidates: List[Path] = []
    if explicit:
        candidates.append(Path(explicit))
    env = os.environ.get("PERF_BENCH")
    if env:
        candidates.append(Path(env))
    for build in ("build", "build-buggy"):
        for name in ("perf_bench.exe", "perf_bench"):
            candidates.append(ROOT / build / name)
    for candidate in candidates:
        resolved = candidate if candidate.is_absolute() else (Path.cwd() / candidate).resolve()
        if resolved.is_file():
            return resolved
    raise SystemExit(
        "perf_harness: perf_bench not found; run `make test` first or pass --bench"
    )


def compiler_version() -> str:
    compiler = shutil.which("gcc") or shutil.which("cc")
    if compiler is None:
        return "unknown"
    try:
        proc = subprocess.run([compiler, "--version"], capture_output=True,
                              text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        return "unknown"
    return (proc.stdout.splitlines() or ["unknown"])[0].strip()


def build_command(bench: Path, args: argparse.Namespace, case: Dict[str, Any]) -> List[str]:
    return [
        str(bench),
        "--mode", case["mode"],
        "--frames", str(args.frames),
        "--batch", str(args.batch),
        "--warmup", str(args.warmup),
        "--ring", str(case["ring"]),
        "--size", str(args.size),
        "--coalesce-pkts", str(case["coalesce_pkts"]),
        "--coalesce-us", str(case["coalesce_us"]),
        "--queues", str(case["queues"]),
        "--json",
    ]


def validate(record: Dict[str, Any], args: argparse.Namespace,
             case: Dict[str, Any]) -> None:
    expected = {
        "tool": "perf_bench",
        "mode": case["mode"],
        "frames": args.frames,
        "batch": args.batch,
        "warmup": args.warmup,
        "ring_entries": case["ring"],
        "frame_size": args.size,
        "coalesce_pkts": case["coalesce_pkts"],
        "coalesce_us": case["coalesce_us"],
        "queues": case["queues"],
    }
    for key, want in expected.items():
        if record.get(key) != want:
            raise RuntimeError(f"field {key}: expected {want!r}, got {record.get(key)!r}")
    for key in ("tx_packets", "rx_packets"):
        if record.get(key) != args.frames:
            raise RuntimeError(f"{key}={record.get(key)} != frames={args.frames}")
    for key in ("tx_errors", "rx_errors", "rx_dropped"):
        if record.get(key) != 0:
            raise RuntimeError(f"{key}={record.get(key)} (expected 0)")
    if record.get("elapsed_ns", 0) <= 0:
        raise RuntimeError("elapsed_ns must be positive")
    callbacks = record.get("irq_callbacks", -1)
    if case["mode"] == "irq" and callbacks <= 0:
        raise RuntimeError(f"irq mode reported {callbacks} callbacks")
    if case["mode"] == "poll" and callbacks != 0:
        raise RuntimeError(f"poll mode reported {callbacks} callbacks")


def run_case(bench: Path, args: argparse.Namespace, case: Dict[str, Any]) -> List[Dict[str, Any]]:
    runs: List[Dict[str, Any]] = []
    command = build_command(bench, args, case)
    for repeat in range(1, args.repeats + 1):
        proc = subprocess.run(command, capture_output=True, text=True, cwd=str(ROOT))
        if proc.returncode != 0:
            raise RuntimeError(f"perf_bench exited {proc.returncode}: {proc.stderr.strip()}")
        lines = [line for line in proc.stdout.splitlines() if line.strip().startswith("{")]
        if not lines:
            raise RuntimeError(f"no JSON line in stdout: {proc.stdout!r}")
        record = json.loads(lines[-1])
        validate(record, args, case)
        runs.append({
            "repeat": repeat,
            "command": shlex.join(command),
            "json": record,
            "stderr": proc.stderr.strip(),
        })
    return runs


def median(values: List[Any], integer: bool = False) -> float | int:
    value = statistics.median(values)
    return int(round(value)) if integer else round(float(value), 3)


def aggregate(case: Dict[str, Any], args: argparse.Namespace,
              runs: List[Dict[str, Any]]) -> Dict[str, Any]:
    metrics = [run["json"] for run in runs]
    return {
        "case": case["name"],
        "groups": ",".join(case["groups"]),
        "mode": case["mode"],
        "ring_entries": case["ring"],
        "frame_size": args.size,
        "coalesce_pkts": case["coalesce_pkts"],
        "coalesce_us": case["coalesce_us"],
        "queues": case["queues"],
        "frames": args.frames,
        "batch": args.batch,
        "warmup": args.warmup,
        "repeats": len(runs),
        "pps_median": median([m["pps"] for m in metrics]),
        "mbps_median": median([m["mbps"] for m in metrics]),
        "p50_ns_median": median([m["p50_ns"] for m in metrics], integer=True),
        "p99_ns_median": median([m["p99_ns"] for m in metrics], integer=True),
        "elapsed_ns_median": median([m["elapsed_ns"] for m in metrics], integer=True),
        "irq_callbacks_median": median([m["irq_callbacks"] for m in metrics], integer=True),
    }


def write_csv(path: Path, rows: List[Dict[str, Any]]) -> None:
    with path.open("w", newline="", encoding="utf-8") as handle:
        writer = csv.DictWriter(handle, fieldnames=CSV_FIELDS)
        writer.writeheader()
        for row in rows:
            writer.writerow({key: row[key] for key in CSV_FIELDS})


def write_markdown(path: Path, generated: str, bench: Path,
                   args: argparse.Namespace, rows: List[Dict[str, Any]]) -> None:
    lines = [
        "# Measured performance results",
        "",
        f"- Generated: {generated}",
        f"- Backend: `{bench.relative_to(ROOT) if bench.is_relative_to(ROOT) else bench}`",
        f"- Python: {platform.python_version()} / {platform.platform()}",
        f"- Compiler: `{compiler_version()}`",
        f"- Frames: {args.frames}, batch: {args.batch}, warm-up batches: {args.warmup}, "
        f"frame size: {args.size} bytes",
        f"- Repeats per case: {args.repeats}; values below are medians",
        "",
        "Each batch submits N loopback frames and drains N RX frames. Wall-clock time",
        "comes from a monotonic timer; interrupt coalescing advances simulated device",
        "time with `ethsdk_tick`, and each latched ICR is serviced when it fires.",
        "No sleep, no hardware, no estimates.",
        "",
        "| Case | Mode | Ring | Coalesce | Queues | pps | Mbps | p50 ns | p99 ns | IRQs |",
        "| ---- | ---- | ---- | -------- | ------ | --- | ---- | ------ | ------ | ---- |",
    ]
    for row in rows:
        lines.append(
            f"| {row['case']} | {row['mode']} | {row['ring_entries']} | "
            f"{row['coalesce_pkts']}pkts/{row['coalesce_us']}us | "
            f"{row['queues']} | {row['pps_median']:.3f} | "
            f"{row['mbps_median']:.3f} | {row['p50_ns_median']} | "
            f"{row['p99_ns_median']} | {row['irq_callbacks_median']} |"
        )
    lines += [
        "",
        "Per-run commands, JSON and stderr are in `raw_runs.json`. Plots are rendered",
        "from `results.csv` by `tools/perf_plot.py`.",
        "",
    ]
    path.write_text("\n".join(lines), encoding="utf-8")


def maybe_plot(out_dir: Path) -> None:
    script = ROOT / "tools" / "perf_plot.py"
    if not script.is_file():
        print("perf_harness: warning: perf_plot.py missing; skipping plots", file=sys.stderr)
        return
    proc = subprocess.run(
        [sys.executable, str(script), "--csv", str(out_dir / "results.csv"),
         "--out-dir", str(out_dir)],
        capture_output=True, text=True, cwd=str(ROOT),
    )
    if proc.returncode != 0:
        print(f"perf_harness: warning: plotting skipped ({proc.stderr.strip()})",
              file=sys.stderr)
        return
    if proc.stdout.strip():
        print(proc.stdout.strip())


def main() -> int:
    args = parse_args()
    if args.frames <= 0 or args.batch <= 0 or args.warmup < 0 or args.size < 46 \
            or args.repeats <= 0:
        raise SystemExit("perf_harness: invalid frames/batch/warmup/size/repeats")
    if args.frames % args.batch != 0:
        raise SystemExit("perf_harness: --frames must be divisible by --batch")
    if args.batch > 16:
        raise SystemExit("perf_harness: --batch must be <= 16 (smallest ring)")

    bench = discover_bench(args.bench)
    out_dir = Path(args.output_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    generated = dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds")

    print(f"perf_harness: backend={bench}")
    case_payloads: List[Dict[str, Any]] = []
    aggregates: List[Dict[str, Any]] = []
    for case in CASES:
        runs = run_case(bench, args, case)
        row = aggregate(case, args, runs)
        aggregates.append(row)
        case_payloads.append({
            "name": case["name"],
            "groups": case["groups"],
            "mode": case["mode"],
            "ring_entries": case["ring"],
            "frame_size": args.size,
            "coalesce_pkts": case["coalesce_pkts"],
            "coalesce_us": case["coalesce_us"],
            "queues": case["queues"],
            "runs": runs,
        })
        print(f"  {case['name']:<14} pps={row['pps_median']:.0f} "
              f"p99={row['p99_ns_median']}ns ({len(runs)} runs)")

    raw = {
        "generated_utc": generated,
        "tool": "perf_harness",
        "version": 1,
        "environment": {
            "python": platform.python_version(),
            "platform": platform.platform(),
            "compiler": compiler_version(),
            "perf_bench": str(bench),
        },
        "configuration": {
            "frames": args.frames,
            "batch": args.batch,
            "warmup": args.warmup,
            "frame_size": args.size,
            "repeats": args.repeats,
        },
        "methodology": {
            "clock": "monotonic wall clock around each timed batch",
            "work_item": "submit N loopback frames + drain N RX frames",
            "percentiles": "nearest rank per run, then median across repeats",
            "interrupt_time": "coalescing deadlines advanced by ethsdk_tick (simulated)",
            "irq_service": "pending ICR serviced whenever the threshold/timer fires",
            "hardware": "none; userspace simulator only",
        },
        "cases": case_payloads,
        "aggregates": aggregates,
    }
    raw_path = out_dir / "raw_runs.json"
    csv_path = out_dir / "results.csv"
    md_path = out_dir / "results.md"
    raw_path.write_text(json.dumps(raw, indent=2) + "\n", encoding="utf-8")
    write_csv(csv_path, aggregates)
    write_markdown(md_path, generated, bench, args, aggregates)
    print(f"perf_harness: wrote {raw_path.name}, {csv_path.name}, {md_path.name}")

    if not args.no_plot:
        maybe_plot(out_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
