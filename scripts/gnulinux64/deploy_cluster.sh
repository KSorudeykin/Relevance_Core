#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
# Usage: ./scripts/gnulinux64/deploy_cluster.sh <ssh_user> <Px> <Py> <rank0_ip> <rank1_ip> ...

set -euo pipefail

if [[ $# -lt 5 ]]; then
    echo "Usage: $0 <ssh_user> <Px> <Py> <rank0_ip> <rank1_ip> ..."
    exit 1
fi

SSH_USER="$1"
PX="$2"
PY="$3"
shift 3
NODES=("$@")
RANK_COUNT="${#NODES[@]}"

if (( PX * PY != RANK_COUNT )); then
    echo "Error: Px ($PX) * Py ($PY) must equal node count ($RANK_COUNT)"
    exit 1
fi

REMOTE_BIN="~/Relevance_Core/build/linux/examples/kolmogorov_hpc"
echo "=== Launching ${PX}x${PY} ($RANK_COUNT-Rank) 2D Cartesian Torus Cluster ==="

PIDS=()
for (( r=0; r<RANK_COUNT; r++ )); do
    TX=$(( r % PX ))
    TY=$(( r / PX ))

    NORTH_TY=$(( (TY + 1) % PY ))
    NORTH_IDX=$(( NORTH_TY * PX + TX ))

    EAST_TX=$(( (TX + 1) % PX ))
    EAST_IDX=$(( TY * PX + EAST_TX ))

    PARENT_IDX=$(( r & (r - 1) ))

    NODE_IP="${NODES[$r]}"
    NORTH_IP="${NODES[$NORTH_IDX]}"
    EAST_IP="${NODES[$EAST_IDX]}"
    PARENT_IP="${NODES[$PARENT_IDX]}"

    echo "  -> Rank $r (${TX},${TY}) on $NODE_IP (North: $NORTH_IP | East: $EAST_IP | Tree Parent: $PARENT_IP)"
    ssh -o StrictHostKeyChecking=no "${SSH_USER}@${NODE_IP}" \
        "${REMOTE_BIN} --rank=${r} --ranks=${RANK_COUNT} --px=${PX} --py=${PY} --north-ip=${NORTH_IP} --east-ip=${EAST_IP} --parent-ip=${PARENT_IP}" &
    PIDS+=($!)
done

FAILED=0
for pid in "${PIDS[@]}"; do
    if ! wait "$pid"; then
        ((FAILED++))
    fi
done

echo "=== 2D Torus Cluster Run Complete | Failed Ranks: $FAILED ==="
exit "$FAILED"