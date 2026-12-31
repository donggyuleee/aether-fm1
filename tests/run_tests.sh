#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "=== 1. Running C99 DSP Unit Tests & SRAM Budget Checks ==="
make test

echo "=== 2. Building fm1-base Host Simulator ==="
./build.sh --host

echo "=== 3. Running fm1-base Host Simulator Scripted UI/Audio/Flash Tests ==="
mkdir -p app/build/host-out
app/build/host/aether_host tests/basic.txt app/build/host-out
echo "=== ALL AETHER-1 TESTS PASSED ==="
