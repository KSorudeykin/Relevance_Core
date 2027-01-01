#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Usage: ./scripts/gnulinux64/run_azure_kolmogorov_viz.sh [small|medium|large] [all|vorticity|velocity|pressure|charts] [Location]

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/azure_cluster_helpers.sh"

PRESET="${1:-small}"
MODE="${2:-all}"
LOCATION="${3:-polandcentral}"
VM_SIZE="${VM_SIZE:-Standard_D4s_v5}"
ADMIN_USER="${ADMIN_USER:-azureuser}"
SSH_KEY_PATH="${SSH_KEY_PATH:-$HOME/.ssh/id_rsa.pub}"
DEFAULT_REPO_URL="https://github.com/KSorudeykin/Relevance_Core.git"
REPO_URL="${REPO_URL:-$DEFAULT_REPO_URL}"
BRANCH="${BRANCH:-main}"

case "$PRESET" in
    small)  PX=2;  PY=2;  NX=512;   NY=512;   STEPS=200;   STRIDE=20;  BATCH=25 ;;
    medium) PX=3;  PY=5;  NX=1920;  NY=1920;  STEPS=1200;  STRIDE=100; BATCH=25 ;;
    large)  PX=25; PY=40; NX=16000; NY=16000; STEPS=1200;  STRIDE=100; BATCH=50 ;;
    *)
        echo "Usage: $0 [small|medium|large] [all|vorticity|velocity|pressure|charts] [Location]" >&2
        exit 1
        ;;
esac

echo "=== [0/5] Building native C++20 kolmogorov_viz renderer ==="
bash "${SCRIPT_DIR}/build.sh" kolmogorov-viz

RANK_COUNT=$(( PX * PY ))
RUN_ID="$(date +%Y%m%d_%H%M%S)"
RG="rg-relevance-hpc-${RUN_ID}"
LOG_DIR="./build/azure_logs/${RUN_ID}"
TILES_DIR="${LOG_DIR}/tiles"
VIZ_OUT="${LOG_DIR}/viz"
mkdir -p "$TILES_DIR" "$VIZ_OUT"

if [[ ! -f "$SSH_KEY_PATH" ]]; then
    mkdir -p "$(dirname "$SSH_KEY_PATH")"
    ssh-keygen -t rsa -b 4096 -f "${SSH_KEY_PATH%.pub}" -N "" >/dev/null
fi

trap 'cleanup_azure_cluster "$RG"' EXIT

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

echo "[Stage 2/5] Compiling kolmogorov-hpc on all ${RANK_COUNT} Azure nodes..."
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

echo "[Stage 3/5] Running ${PX}x${PY} (${RANK_COUNT}-Rank) Kolmogorov Simulation (${NX}x${NY}, Steps=${STEPS}, VizStride=${STRIDE})..."
RUN_PIDS=()
for (( r=0; r<RANK_COUNT; r++ )); do
    TX=$(( r % PX ))
    TY=$(( r / PX ))
    NORTH_IDX=$(( ((TY + 1) % PY) * PX + TX ))
    EAST_IDX=$(( TY * PX + ((TX + 1) % PX) ))
    PARENT_IDX=$(( r & (r - 1) ))

    REMOTE_RUN="mkdir -p /home/${ADMIN_USER}/viz_tiles && stdbuf -oL -eL ~/Relevance_Core/build/linux/examples/kolmogorov_hpc --rank=${r} --ranks=${RANK_COUNT} --px=${PX} --py=${PY} --nx=${NX} --ny=${NY} --steps=${STEPS} --viz-dir=/home/${ADMIN_USER}/viz_tiles --viz-stride=${STRIDE} --workers=0 --north-ip=${PRIV_IPS[$NORTH_IDX]} --east-ip=${PRIV_IPS[$EAST_IDX]} --parent-ip=${PRIV_IPS[$PARENT_IDX]}"
    ssh "${SSH_OPTS[@]}" "${ADMIN_USER}@${PUB_IPS[$r]}" "$REMOTE_RUN" >"${LOG_DIR}/run_rank_${r}.log" 2>&1 &
    RUN_PIDS+=($!)
done

RUN_FAIL=0
for (( r=0; r<RANK_COUNT; r++ )); do
    if ! wait "${RUN_PIDS[$r]}"; then
        ((RUN_FAIL++))
    fi
done

if (( RUN_FAIL > 0 )); then
    echo "ABORTING: ${RUN_FAIL} / ${RANK_COUNT} rank(s) failed during simulation." >&2
    exit 1
fi

echo "[Stage 4/5] Collecting binary tile snapshots from all ${RANK_COUNT} Azure nodes..."
for (( r=0; r<RANK_COUNT; r++ )); do
    NODE_TMP="${TILES_DIR}/node_${r}"
    mkdir -p "$NODE_TMP"
    scp -r "${SSH_OPTS[@]}" "${ADMIN_USER}@${PUB_IPS[$r]}:/home/${ADMIN_USER}/viz_tiles" "$NODE_TMP" >/dev/null 2>&1
    find "$NODE_TMP" -type f -name "tile_r*_s*.bin" -exec mv -f {} "${TILES_DIR}/" \;
    rm -rf "$NODE_TMP"
    echo "  Downloaded Rank $(( r + 1 )) / ${RANK_COUNT}"
done

echo "[Stage 5/5] Stitching global frames & rendering C++20 visualizations (Mode=${MODE})..."
./build/linux/examples/kolmogorov_viz "--tiles-dir=${TILES_DIR}" "--out-dir=${VIZ_OUT}" "--mode=${MODE}"

if ! command -v ffmpeg >/dev/null 2>&1; then
    read -r -p "Optional: 'ffmpeg' is not installed (needed to convert GIF animations to MP4). Install via apt-get now? [y/N] " REPLY
    if [[ "$REPLY" =~ ^[Yy]$ ]]; then
        sudo apt-get update -qq && sudo apt-get install -y ffmpeg
    fi
fi

if command -v ffmpeg >/dev/null 2>&1; then
    for gif in "${VIZ_OUT}"/*.gif; do
        [[ -e "$gif" ]] || continue
        mp4="${gif%.gif}.mp4"
        ffmpeg -y -loglevel error -i "$gif" -movflags faststart -pix_fmt yuv420p -vf "scale=trunc(iw/2)*2:trunc(ih/2)*2" "$mp4"
    done
    echo "  Encoded MP4 videos alongside GIF89a & BMP visualizations in: ${VIZ_OUT}"
fi

echo "VERDICT: FLYING SHIT - Multi-node Azure visualizations rendered to ${VIZ_OUT}"
