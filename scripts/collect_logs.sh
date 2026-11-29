#!/usr/bin/env bash
# Collect a reproducible EthSDK support bundle from the built tools.
# Usage: scripts/collect_logs.sh [--build-dir build] [--out-dir DIR] [--level debug]
set -euo pipefail

script_dir="${BASH_SOURCE[0]%/*}"
if [ "$script_dir" = "${BASH_SOURCE[0]}" ]; then
    script_dir=.
fi
repo_root="$(cd "$script_dir/.." && pwd)"

CMAKE_BIN="${CMAKE:-cmake}"
build_dir="build"
out_dir=""
level="debug"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --build-dir)
            [ "$#" -ge 2 ] || { echo "collect_logs: --build-dir needs a value" >&2; exit 2; }
            build_dir="$2"; shift 2 ;;
        --out-dir)
            [ "$#" -ge 2 ] || { echo "collect_logs: --out-dir needs a value" >&2; exit 2; }
            out_dir="$2"; shift 2 ;;
        --level)
            [ "$#" -ge 2 ] || { echo "collect_logs: --level needs a value" >&2; exit 2; }
            level="$2"; shift 2 ;;
        -h|--help)
            echo "Usage: scripts/collect_logs.sh [--build-dir DIR] [--out-dir DIR] [--level LEVEL]"
            exit 0 ;;
        *)
            echo "collect_logs: unknown argument: $1" >&2
            exit 2 ;;
    esac
done

absolute_path() {
    case "$1" in
        /*|[A-Za-z]:*) printf '%s' "$1" ;;
        *) printf '%s/%s' "$repo_root" "$1" ;;
    esac
}

find_binary() {
    local dir="$1" name="$2"
    if [ -x "$dir/$name.exe" ]; then
        printf '%s' "$dir/$name.exe"
    elif [ -x "$dir/$name" ]; then
        printf '%s' "$dir/$name"
    else
        return 1
    fi
}

python_works() {
    "$1" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)' \
        >/dev/null 2>&1
}

python_bin=""
for candidate in python3 python; do
    if python_works "$candidate"; then
        python_bin="$candidate"
        break
    fi
done

stamp="unknown"
if [ -n "$python_bin" ]; then
    stamp="$("$python_bin" -c 'import datetime; print(datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ"))')"
fi
if [ -z "$out_dir" ]; then
    out_dir="$repo_root/artifacts/support/$stamp"
else
    out_dir="$(absolute_path "$out_dir")"
fi
build_path="$(absolute_path "$build_dir")"
buggy_path="$(absolute_path build-buggy)"

"$CMAKE_BIN" -E make_directory "$out_dir"
"$CMAKE_BIN" -E make_directory "$out_dir/docs"

say() {
    printf '%s\n' "$*"
}

capture() {
    local target="$1"
    shift
    printf '+'
    printf ' %q' "$@"
    printf ' > %q\n' "$target"
    "$@" > "$target" 2>&1
}

first_line() {
    "$@" 2>/dev/null | { IFS= read -r line; printf '%s' "$line"; }
}

fae_bin="$(find_binary "$build_path" fae_debug)" || {
    echo "collect_logs: fae_debug not built; run scripts/bringup.sh first" >&2
    exit 1
}
perf_bin="$(find_binary "$build_path" perf_bench)" || {
    echo "collect_logs: perf_bench not built; run scripts/bringup.sh first" >&2
    exit 1
}

{
    printf '# EthSDK support bundle\n\n'
    printf 'generated_utc: %s\n' "$stamp"
    printf 'repo: %s\n' "$repo_root"
    printf 'git_commit: %s\n' "$(git -C "$repo_root" rev-parse HEAD 2>/dev/null || printf unknown)"
    printf 'host: %s\n' "${OSTYPE:-unknown}"
    printf 'build_dir: %s\n' "$build_path"
    printf 'log_level: %s\n' "$level"
    printf 'cmake: %s\n' "$(first_line "$CMAKE_BIN" --version)"
    if command -v gcc >/dev/null 2>&1; then
        printf 'compiler: %s\n' "$(first_line gcc --version)"
    fi
    if [ -n "$python_bin" ]; then
        printf 'python: %s\n' "$(first_line "$python_bin" --version)"
    fi
} > "$out_dir/manifest.txt"

for doc in COMPATIBILITY.md DESIGN.md PERFORMANCE.md RELEASE_NOTES.md; do
    if [ -f "$repo_root/docs/$doc" ]; then
        "$CMAKE_BIN" -E copy_if_different "$repo_root/docs/$doc" "$out_dir/docs/$doc"
    fi
done
shopt -s nullglob
for case_doc in "$repo_root"/docs/cases/*.md; do
    case_name="${case_doc##*/}"
    "$CMAKE_BIN" -E copy_if_different "$case_doc" "$out_dir/docs/$case_name"
done
shopt -u nullglob

for artifact in results.csv results.md raw_runs.json; do
    if [ -f "$repo_root/docs/perf/$artifact" ]; then
        "$CMAKE_BIN" -E copy_if_different "$repo_root/docs/perf/$artifact" \
            "$out_dir/$artifact"
    fi
done

capture "$out_dir/fae_debug_state.txt" \
    "$fae_bin" --level "$level" --frames 8 --regs --rings --state
capture "$out_dir/full_ring_replay.txt" \
    "$fae_bin" --level "$level" --burst 16 --rings
capture "$out_dir/vlan_state.txt" \
    "$fae_bin" --level "$level" --vlan 100 --frames 4 --state
capture "$out_dir/queue0_rings.txt" \
    "$fae_bin" --level "$level" --queue 0 --rings
capture "$out_dir/perf_bench_poll.json" \
    "$perf_bin" --frames 1024 --batch 8 --mode poll --json
capture "$out_dir/perf_bench_irq.json" \
    "$perf_bin" --frames 1024 --batch 8 --mode irq --coalesce-pkts 4 \
    --coalesce-us 100 --json

buggy_bin="$(find_binary "$buggy_path" fae_debug || true)"
if [ -n "$buggy_bin" ]; then
    capture "$out_dir/fae_debug_buggy.txt" \
        "$buggy_bin" --level "$level" --burst 16 --rings
else
    printf 'buggy build not present; run scripts/bringup.sh then make bugs\n' \
        > "$out_dir/fae_debug_buggy.txt"
fi

if [ -n "$python_bin" ]; then
    "$python_bin" - "$out_dir" > "$out_dir/SHA256SUMS" <<'PY'
import hashlib
import pathlib
import sys

root = pathlib.Path(sys.argv[1])
for path in sorted(root.rglob("*")):
    if path.is_file() and path.name != "SHA256SUMS":
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        print(f"{digest}  {path.relative_to(root).as_posix()}")
PY
fi

say "Support bundle: $out_dir"
for entry in "$out_dir"/*; do
    if [ -f "$entry" ]; then
        say "  ${entry##*/}"
    fi
done
