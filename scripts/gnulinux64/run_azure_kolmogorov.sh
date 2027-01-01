#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Usage: ./scripts/gnulinux64/run_azure_kolmogorov.sh [small|medium|large] [Location] [MaxSec]

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/azure_cluster_helpers.sh"

PRESET="${1:-small}"
LOCATION="${2:-polandcentral}"
MAX_SEC="${3:-0}"
VM_SIZE="${VM_SIZE:-Standard_D4s_v5}"
ADMIN_USER="${ADMIN_USER:-azureuser}"
SSH_KEY_PATH="${SSH_KEY_PATH:-$HOME/.ssh/id_rsa.pub}"
DEFAULT_REPO_URL="https://github.com/KSorudeykin/Relevance_Core"
REPO_URL="${REPO_URL:-$DEFAULT_REPO_URL}"
BRANCH="${BRANCH:-main}"

case "$PRESET" in
    small)  PX=2;  PY=2;  NX=512;   NY=512;   STEPS=200;   BATCH=25 ;;
    medium) PX=3;  PY=5;  NX=1920;  NY=1920;  STEPS=12800; BATCH=25 ;;
    large)  PX=25; PY=40; NX=16000; NY=16000; STEPS=12800; BATCH=50 ;;
    *)
        echo "Usage: $0 [small|medium|large] [Location] [MaxSec]" >&2
        exit 1
        ;;
esac

RANK_COUNT=$(( PX * PY ))
RUN_ID="$(date +%Y%m%d_%H%M%S)"
RG="rg-relevance-hpc-${RUN_ID}"
LOG_DIR="./build/azure_logs/${RUN_ID}"
mkdir -p "$LOG_DIR"

if [[ ! -f "$SSH_KEY_PATH" ]]; then
    mkdir -p "$(dirname "$SSH_KEY_PATH")"
    ssh-keygen -t rsa -b 4096 -f "${SSH_KEY_PATH%.pub}" -N "" >/dev/null
fi

trap 'cleanup_azure_cluster "$RG"' EXIT

echo "=================================================================="
echo " Azure HPC Cluster Test [Preset=${PRESET}]: ${PX}x${PY} (${RANK_COUNT} VMs) | Grid: ${NX}x${NY} | Steps: ${STEPS} | MaxSec: ${MAX_SEC}"
echo " Resource Group: ${RG} | Logs: ${LOG_DIR}"
echo "=================================================================="

provision_azure_cluster "$RG" "$LOCATION" "$RANK_COUNT" "$VM_SIZE" "$ADMIN_USER" "$SSH_KEY_PATH" "$BATCH"

declare -a PRIV_IPS PUB_IPS
while IFS=$'\t' read -r vm_name priv_ip pub_ip; do
    if [[ "$vm_name" =~ ^hpc-rank-([0-9]+)$ ]]; then
        idx="${BASH_REMATCH[1]}"
        PRIV_IPS[$idx]="$priv_ip"
        PUB_IPS[$idx]="$pub_ip"
    fi
done < <(az vm list-ip-addresses --resource-group "$RG" \
    --query "[].{name:virtualMachine.name, priv:virtualMachine.network.privateIpAddresses[0], pub:virtualMachine.network.publicIpAddresses[0]}" -o tsv)

SSH_OPTS=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10)

echo "[Stage 2/4] Checking out '${BRANCH}' and compiling kolmogorov-hpc on all ${RANK_COUNT} VMs..."
BUILD_CMD="set -euo pipefail; export DEBIAN_FRONTEND=noninteractive; sudo apt-get update -qq && sudo apt-get install -y -qq g++ git >/dev/null 2>&1; rm -rf ~/Relevance_Core; git clone --depth 1 --branch ${BRANCH} ${REPO_URL} ~/Relevance_Core; cd ~/Relevance_Core; chmod +x scripts/gnulinux64/*.sh; bash ./scripts/gnulinux64/build.sh kolmogorov-hpc"

BUILD_PIDS=()
for (( r=0; r<RANK_COUNT; r++ )); do
    (
        for try in $(seq 1 12); do
            if ssh "${SSH_OPTS[@]}" "${ADMIN_USER}@${PUB_IPS[$r]}" "$BUILD_CMD" >"${LOG_DIR}/compile_rank_${r}.log" 2>&1; then
                exit 0
            fi
            sleep 3
        done
        exit 1
    ) &
    BUILD_PIDS+=($!)
done

BUILD_FAIL=0
for (( r=0; r<RANK_COUNT; r++ )); do
    if ! wait "${BUILD_PIDS[$r]}"; then
        echo "--- FAILED NODE: hpc-rank-${r} (${PUB_IPS[$r]}) ---" >&2
        cat "${LOG_DIR}/compile_rank_${r}.log" >&2
        ((BUILD_FAIL++))
    fi
done

if (( BUILD_FAIL > 0 )); then
    echo "ABORTING CLUSTER RUN: ${BUILD_FAIL} / ${RANK_COUNT} node(s) failed compilation." >&2
    exit 1
fi
echo "  Compilation Gate PASSED: All ${RANK_COUNT} / ${RANK_COUNT} nodes built kolmogorov_hpc cleanly."

echo "[Stage 3/4] Running ${PX}x${PY} (${RANK_COUNT}-Rank) Kolmogorov Cluster (${NX}x${NY}, Steps=${STEPS}, MaxSec=${MAX_SEC})..."
RUN_PIDS=()
for (( r=0; r<RANK_COUNT; r++ )); do
    TX=$(( r % PX ))
    TY=$(( r / PX ))
    NORTH_IDX=$(( ((TY + 1) % PY) * PX + TX ))
    EAST_IDX=$(( TY * PX + ((TX + 1) % PX) ))
    PARENT_IDX=$(( r & (r - 1) ))

    REMOTE_RUN="stdbuf -oL -eL ~/Relevance_Core/build/linux/examples/kolmogorov_hpc --rank=${r} --ranks=${RANK_COUNT} --px=${PX} --py=${PY} --nx=${NX} --ny=${NY} --steps=${STEPS} --max-sec=${MAX_SEC} --workers=0 --north-ip=${PRIV_IPS[$NORTH_IDX]} --east-ip=${PRIV_IPS[$EAST_IDX]} --parent-ip=${PRIV_IPS[$PARENT_IDX]}"
    ssh "${SSH_OPTS[@]}" "${ADMIN_USER}@${PUB_IPS[$r]}" "$REMOTE_RUN" >"${LOG_DIR}/run_rank_${r}.log" 2>&1 &
    RUN_PIDS+=($!)
done

RUN_FAIL=0
for (( r=0; r<RANK_COUNT; r++ )); do
    if ! wait "${RUN_PIDS[$r]}"; then
        ((RUN_FAIL++))
    fi
done

echo "[Stage 4/4] Rank 0 Global Output:"
cat "${LOG_DIR}/run_rank_0.log"
echo "=== Evaluation Summary: $(( RANK_COUNT - RUN_FAIL )) / ${RANK_COUNT} ranks succeeded | Logs: ${LOG_DIR} ==="
exit "$RUN_FAIL"
