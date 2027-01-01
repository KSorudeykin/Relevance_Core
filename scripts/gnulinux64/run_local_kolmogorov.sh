#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Usage: ./scripts/gnulinux64/run_local_kolmogorov.sh [Px] [Py] [Nx] [Ny] [Steps] [Workers] [MaxSec]

set -euo pipefail

PX="${1:-2}"
PY="${2:-2}"
NX="${3:-256}"
NY="${4:-256}"
STEPS="${5:-12}"
WORKERS="${6:-2}"
MAX_SEC="${7:-0}"

RANK_COUNT=$(( PX * PY ))
if (( RANK_COUNT < 1 )); then
    echo "Error: Px ($PX) * Py ($PY) must be >= 1" >&2
    exit 1
fi
if (( NX % PX != 0 || NY % PY != 0 )); then
    echo "Error: Grid (${NX}x${NY}) must be divisible by topology (${PX}x${Py})" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
bash "${SCRIPT_DIR}/build.sh" kolmogorov-hpc

EXE_PATH="./build/linux/examples/kolmogorov_hpc"
echo "=== Launching Local ${PX}x${PY} ($RANK_COUNT-Rank) Kolmogorov Cluster (${NX}x${NY}, Steps=$STEPS, MaxSec=$MAX_SEC, Workers/Rank=$WORKERS) ==="

PIDS=()
for (( r=0; r<RANK_COUNT; r++ )); do
    "$EXE_PATH" \
        --rank="$r" \
        --ranks="$RANK_COUNT" \
        --px="$PX" \
        --py="$PY" \
        --nx="$NX" \
        --ny="$NY" \
        --steps="$STEPS" \
        --max-sec="$MAX_SEC" \
        --workers="$WORKERS" \
        --north-ip=127.0.0.1 \
        --east-ip=127.0.0.1 \
        --parent-ip=127.0.0.1 &
    PIDS+=($!)
done

FAILED=0
for pid in "${PIDS[@]}"; do
    if ! wait "$pid"; then
        ((FAILED++))
    fi
done

echo "=== Local Kolmogorov Cluster Complete | Active Ranks: $RANK_COUNT | Failed Ranks: $FAILED ==="
exit "$FAILED"
