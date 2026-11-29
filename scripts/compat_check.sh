#!/usr/bin/env bash
# Verify the host/toolchain and the built SDK against the compatibility matrix.
# Usage: scripts/compat_check.sh [--build-dir build] [--strict]
set -euo pipefail

script_dir="${BASH_SOURCE[0]%/*}"
if [ "$script_dir" = "${BASH_SOURCE[0]}" ]; then
    script_dir=.
fi
repo_root="$(cd "$script_dir/.." && pwd)"

CMAKE_BIN="${CMAKE:-cmake}"
build_dir="build"
strict=0

while [ "$#" -gt 0 ]; do
    case "$1" in
        --build-dir)
            [ "$#" -ge 2 ] || { echo "compat_check: --build-dir needs a value" >&2; exit 2; }
            build_dir="$2"; shift 2 ;;
        --strict)
            strict=1; shift ;;
        -h|--help)
            echo "Usage: scripts/compat_check.sh [--build-dir DIR] [--strict]"
            exit 0 ;;
        *)
            echo "compat_check: unknown argument: $1" >&2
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

first_line() {
    "$@" 2>/dev/null | { IFS= read -r line; printf '%s' "$line"; }
}

version_triplet() {
    if [[ "$1" =~ ([0-9]+)\.([0-9]+)\.([0-9]+) ]]; then
        printf '%s %s %s\n' "${BASH_REMATCH[1]}" "${BASH_REMATCH[2]}" "${BASH_REMATCH[3]}"
    else
        printf '0 0 0\n'
    fi
}

failures=0
pass() { printf 'PASS  %-30s %s\n' "$1" "$2"; }
fail() {
    printf 'FAIL  %-30s %s\n' "$1" "$2"
    failures=$((failures + 1))
}
warn() { printf 'WARN  %-30s %s\n' "$1" "$2"; }

build_path="$(absolute_path "$build_dir")"
printf '=== EthSDK compatibility check ===\n'
printf 'repo: %s\nbuild: %s\n\n' "$repo_root" "$build_path"

# --- Host tools -------------------------------------------------------------
if command -v "$CMAKE_BIN" >/dev/null 2>&1; then
    cmake_line="$(first_line "$CMAKE_BIN" --version)"
    read -r cmake_major cmake_minor cmake_patch <<< "$(version_triplet "$cmake_line")"
    if [ "$cmake_major" -gt 3 ] || \
       { [ "$cmake_major" -eq 3 ] && [ "$cmake_minor" -ge 16 ]; }; then
        pass "CMake >= 3.16" "$cmake_line"
    else
        fail "CMake >= 3.16" "$cmake_line"
    fi
else
    fail "CMake >= 3.16" "cmake not found"
fi

if command -v gcc >/dev/null 2>&1 || command -v cc >/dev/null 2>&1; then
    compiler="$(command -v gcc || command -v cc)"
    pass "C compiler" "$(first_line "$compiler" --version)"
else
    fail "C compiler" "gcc/cc not found"
fi

python_bin=""
for candidate in python3 python; do
    if python_works "$candidate"; then
        python_bin="$candidate"
        break
    fi
done
if [ -n "$python_bin" ]; then
    pass "Python >= 3.8" "$(first_line "$python_bin" --version)"
else
    fail "Python >= 3.8" "no working interpreter"
fi

case "$OSTYPE" in
    msys*|mingw*|cygwin*) pass "Shell" "MSYS/MinGW Bash ($OSTYPE)" ;;
    linux*) pass "Shell" "Linux Bash ($OSTYPE)" ;;
    *) warn "Shell" "untested OSTYPE=$OSTYPE" ;;
esac

# --- Built artifacts --------------------------------------------------------
sdk_test="$(find_binary "$build_path" test_sdk || true)"
perf_bin="$(find_binary "$build_path" perf_bench || true)"
fae_bin="$(find_binary "$build_path" fae_debug || true)"

if [ -n "$sdk_test" ] && "$sdk_test" >/dev/null 2>&1; then
    pass "SDK version/ABI tests" "$sdk_test"
else
    fail "SDK version/ABI tests" "run scripts/bringup.sh first"
fi

if [ -n "$fae_bin" ]; then
    pass "FAE debug CLI" "$fae_bin"
else
    fail "FAE debug CLI" "run scripts/bringup.sh first"
fi

if [ -n "$perf_bin" ] && [ -n "$python_bin" ]; then
    if irq_json="$("$perf_bin" --frames 64 --batch 8 --mode irq --ring 64 \
                    --coalesce-pkts 4 --coalesce-us 100 --json 2>/dev/null)"; then
        if printf '%s\n' "$irq_json" | "$python_bin" -c '
import json
import sys

lines = [line for line in sys.stdin.read().splitlines() if line.strip().startswith("{")]
record = json.loads(lines[-1])
assert record["mode"] == "irq"
assert record["frames"] == 64
assert record["tx_packets"] == 64 and record["rx_packets"] == 64
assert record["tx_errors"] == 0 and record["rx_errors"] == 0
assert record["rx_dropped"] == 0
assert record["irq_callbacks"] > 0
' >/dev/null 2>&1; then
            pass "perf_bench JSON contract" "counters and callbacks valid"
        else
            fail "perf_bench JSON contract" "unexpected JSON fields"
        fi
    else
        fail "perf_bench JSON contract" "backend exited non-zero"
    fi
else
    fail "perf_bench JSON contract" "perf_bench or Python missing"
fi

# --- Committed documents and measured artifacts -----------------------------
for required in docs/COMPATIBILITY.md docs/PERFORMANCE.md docs/perf/results.csv; do
    if [ -s "$repo_root/$required" ]; then
        pass "Artifact $required" "present"
    else
        fail "Artifact $required" "missing or empty"
    fi
done

if [ -n "$python_bin" ] && "$python_bin" -c 'import matplotlib' >/dev/null 2>&1; then
    pass "matplotlib" "import succeeded"
elif [ "$strict" -eq 1 ]; then
    fail "matplotlib" "import failed (--strict)"
else
    warn "matplotlib" "not importable; plots are optional"
fi

printf '\n'
if [ "$failures" -eq 0 ]; then
    printf 'COMPAT CHECK PASS\n'
else
    printf 'COMPAT CHECK FAIL (%d check(s))\n' "$failures"
    exit 1
fi
