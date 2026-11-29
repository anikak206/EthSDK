#!/usr/bin/env bash
# Run the measured perf_bench matrix through the Python harness.
# Usage: scripts/perf_run.sh [--repeats N] [--frames N] [--no-plot]
set -euo pipefail

script_dir="${BASH_SOURCE[0]%/*}"
if [ "$script_dir" = "${BASH_SOURCE[0]}" ]; then
    script_dir=.
fi
repo_root="$(cd "$script_dir/.." && pwd)"

python_works() {
    "$1" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)' \
        >/dev/null 2>&1
}

python_bin="${PYTHON:-}"
if [ -z "$python_bin" ]; then
    for candidate in python3 python; do
        if python_works "$candidate"; then
            python_bin="$candidate"
            break
        fi
    done
    if [ -z "$python_bin" ]; then
        echo "perf_run: need a working Python >= 3.8 (or set PYTHON)" >&2
        exit 1
    fi
elif ! python_works "$python_bin"; then
    echo "perf_run: PYTHON=$python_bin is not a working Python >= 3.8" >&2
    exit 1
fi

script_path="$repo_root/tools/perf_harness.py"
# MSYS/Git Bash paths (/c/...) are not understood by a native Windows Python.
if command -v cygpath >/dev/null 2>&1; then
    script_path="$(cygpath -w "$script_path")"
fi

exec "$python_bin" "$script_path" "$@"
