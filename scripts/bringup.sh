#!/usr/bin/env bash
# Bring up a clean simulated NIC, run the smoke gates, and write a short log.
# Usage: scripts/bringup.sh [--build-dir build] [--skip-tests]
set -euo pipefail

script_dir="${BASH_SOURCE[0]%/*}"
if [ "$script_dir" = "${BASH_SOURCE[0]}" ]; then
    script_dir=.
fi
repo_root="$(cd "$script_dir/.." && pwd)"

CMAKE_BIN="${CMAKE:-cmake}"
build_dir="build"
skip_tests=0

while [ "$#" -gt 0 ]; do
    case "$1" in
        --build-dir)
            [ "$#" -ge 2 ] || { echo "bringup: --build-dir needs a value" >&2; exit 2; }
            build_dir="$2"
            shift 2
            ;;
        --skip-tests)
            skip_tests=1
            shift
            ;;
        -h|--help)
            echo "Usage: scripts/bringup.sh [--build-dir DIR] [--skip-tests]"
            exit 0
            ;;
        *)
            echo "bringup: unknown argument: $1" >&2
            exit 2
            ;;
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

case "$OSTYPE" in
    msys*|mingw*|cygwin*) generator="MinGW Makefiles" ;;
    *) generator="Unix Makefiles" ;;
esac

build_path="$(absolute_path "$build_dir")"
out_dir="$repo_root/artifacts/bringup"
"$CMAKE_BIN" -E make_directory "$out_dir"
log_file="$out_dir/bringup.log"
: > "$log_file"

say() {
    printf '%s\n' "$*"
    printf '%s\n' "$*" >> "$log_file"
}

command_line() {
    local rendered="+" piece
    for arg in "$@"; do
        printf -v piece ' %q' "$arg"
        rendered+="$piece"
    done
    printf '%s' "$rendered"
}

run() {
    local status=0 line
    say ""
    say "$(command_line "$@")"
    if "$@" > "$out_dir/.command.out" 2>&1; then
        status=0
    else
        status=$?
    fi
    while IFS= read -r line || [ -n "$line" ]; do
        printf '%s\n' "$line"
        printf '%s\n' "$line" >> "$log_file"
    done < "$out_dir/.command.out"
    return "$status"
}

say "=== EthSDK bring-up ==="
say "repo: $repo_root"
say "build: $build_path"
say "generator: $generator"
say "log: $log_file"

run "$CMAKE_BIN" -S "$repo_root" -B "$build_path" -G "$generator" \
    -DETHSDK_BUILD_TESTS=ON
run "$CMAKE_BIN" --build "$build_path" --parallel

if [ "$skip_tests" -eq 0 ]; then
    run ctest --test-dir "$build_path" --output-on-failure
else
    say "SKIP: ctest (--skip-tests)"
fi

echo_app="$(find_binary "$build_path" eth_l2_echo)" || {
    echo "bringup: eth_l2_echo not built" >&2
    exit 1
}
irq_app="$(find_binary "$build_path" eth_irq_counter)" || {
    echo "bringup: eth_irq_counter not built" >&2
    exit 1
}
fae_bin="$(find_binary "$build_path" fae_debug)" || {
    echo "bringup: fae_debug not built" >&2
    exit 1
}
perf_bin="$(find_binary "$build_path" perf_bench)" || {
    echo "bringup: perf_bench not built" >&2
    exit 1
}

run "$echo_app" --frames 8 --size 128
run "$irq_app" --frames 6 --coalesce-pkts 2 --coalesce-us 1000
run "$fae_bin" --level info --frames 4 --link up --state
run "$perf_bin" --frames 64 --batch 8 --mode poll --json
run "$perf_bin" --frames 64 --batch 8 --mode irq --coalesce-pkts 4 \
    --coalesce-us 100 --json

"$CMAKE_BIN" -E remove -f "$out_dir/.command.out"

say ""
say "BRINGUP PASS"
say "Next: scripts/compat_check.sh and scripts/collect_logs.sh"
