#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://apache.org
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

set -u

CXX="${CXX:-g++}"
PASSED=0
FAILS=()

check_patterns() {
    local output="$1"
    local label="$2"
    shift 2

    for pattern in "$@"; do
        if ! grep -Fq -- "$pattern" <<< "$output"; then
            FAILS+=("$label missing expected output: '$pattern'")
            return 1
        fi
    done

    return 0
}

# 1. Verify all 10 standard unit, benchmark, example, & scientific HPC configurations
CONFIGS=("unit" "debug" "release" "release-pure" "example" "select-example" "isolated-example" "market-example" "navier-stokes" "kolmogorov-hpc")

for cfg in "${CONFIGS[@]}"; do
    echo "[Mode] $cfg..."
    if ! bash ./scripts/gnulinux64/build.sh "$cfg" >/dev/null 2>&1; then
        FAILS+=("Build failed: $cfg")
        continue
    fi

    case "$cfg" in
        unit)             bin="./build/linux/unit/unit_tests" ;;
        debug)            bin="./build/linux/debug/scheduler" ;;
        release)          bin="./build/linux/release/scheduler" ;;
        release-pure)     bin="./build/linux/release-pure/scheduler" ;;
        example)          bin="./build/linux/examples/basic_usage" ;;
        select-example)   bin="./build/linux/examples/select_cancellation" ;;
        isolated-example) bin="./build/linux/examples/isolated_groups" ;;
        market-example)   bin="./build/linux/examples/local_market" ;;
        navier-stokes)    bin="./build/linux/examples/navier_stokes" ;;
        kolmogorov-hpc)   bin="./build/linux/examples/kolmogorov_hpc" ;;
    esac

    out=$("$bin" 2>&1)
    rc=$?
    if [[ $rc -ne 0 ]]; then
        FAILS+=("Non-zero exit code for $cfg: $rc")
        continue
    fi

    ok=0
    case "$cfg" in
        unit)
            check_patterns "$out" "$cfg" \
                "Total: 32 | Passed: 32 | Failed: 0" && ok=1
            ;;
        debug)
            check_patterns "$out" "$cfg" \
                "Control Commands Received (Expected 6): 6" \
                "Data Packets Received (Expected 4000): 4000" \
                "Data Sequence Sum (Expected 2002000): 2002000" \
                "Cross-Core Exceptions Verified (Expected 4): 4" \
                "Cooperative Safepoint Loops Completed (Expected 8): 8" \
                "Mixed-Priority Tasks Completed (Expected 16): 16" && ok=1
            ;;
        release|release-pure)
            check_patterns "$out" "$cfg" \
                "Control Commands Received (Expected 6): 6" \
                "Data Packets Received (Expected 100000): 100000" \
                "Data Sequence Sum (Expected 1250050000): 1250050000" \
                "Cross-Core Exceptions Verified (Expected 8): 8" \
                "Cooperative Safepoint Loops Completed (Expected 16): 16" \
                "Mixed-Priority Tasks Completed (Expected 16): 16" && ok=1
            ;;
        example)
            check_patterns "$out" "$cfg" \
                "Accumulated Sum (Expected 250500): 250500" && ok=1
            ;;
        select-example)
            check_patterns "$out" "$cfg" \
                "Cancellation Reason Code (Expected 1 = Timeout): 1" && ok=1
            ;;
        isolated-example)
            check_patterns "$out" "$cfg" \
                "Received isolated sum (Expected 5050) = 5050" \
                "All isolated groups finished! Failed groups = 0" && ok=1
            ;;
        market-example)
            check_patterns "$out" "$cfg" \
                "Shop Summary -> Approved: 11 | Rejected: 1 | Revenue (cents): 10500 | Cold-Chain Restocked Units: 30 | Failed Groups: 0" && ok=1
            ;;
        navier-stokes)
            check_patterns "$out" "$cfg" \
                "Grid: 512x512 | Steps: 60 | MG Levels: 8 | Re: 1000 | Workers: 4" \
                "Total Fluid Kinetic Energy (x10^6):" && ok=1
            ;;
        kolmogorov-hpc)
            check_patterns "$out" "$cfg" \
                "Distributed Kolmogorov Turbulence (2 Ranks x 256x128 -> 256x256, Steps=12, Workers/Rank=2," \
                "Cluster Coordinator -> Active Ranks: 2 | Failed Ranks: 0" && ok=1
            ;;
    esac

    if [[ $ok -eq 1 ]]; then
        ((PASSED++))
    fi
done

# 2. Verify all 3 hardware fault-guard traps
FAULT_NAMES=("overflow" "heapoverflow" "doublefree")
FAULT_CODES=(16 16 222)

for i in "${!FAULT_NAMES[@]}"; do
    fname="${FAULT_NAMES[$i]}"
    expected="${FAULT_CODES[$i]}"
    echo "[Fault Guard] $fname..."

    if ! bash ./scripts/gnulinux64/build.sh "$fname" >/dev/null 2>&1; then
        FAILS+=("Fault build failed: $fname")
        continue
    fi

    "./build/linux/fault/$fname" >/dev/null 2>&1
    actual=$?

    if [[ $actual -ne $expected ]]; then
        FAILS+=("$(printf 'Fault guard %s expected 0x%X, got 0x%X' "$fname" "$expected" "$actual")")
    else
        ((PASSED++))
    fi
done

# 3. Verify all 19 standalone tutorial guide steps
INCLUDE_DIRS=(
    -Isrc/runtime/arch
    -Isrc/runtime/arch/gnulinux64
    -Isrc/runtime/core
    -Isrc/runtime/ipc
    -Isrc/runtime/sync
    -Isrc/runtime/telemetry
)

RUNTIME_SOURCES=(
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64Memory.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64Thread.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64Sync.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64Ipc.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64Shm.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64Net.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64IoUringSetup.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64IoUringOps.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64RdmaInit.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64RdmaHandshake.cpp
    src/runtime/arch/gnulinux64/OsAPIGnuLinux64RdmaOps.cpp
    src/runtime/core/TaskAndWorker.cpp
    src/runtime/sync/TaskMutex.cpp
    src/runtime/sync/TaskSync.cpp
    src/runtime/core/SchedulingDiscipline.cpp
    src/runtime/core/TriangularQueue.cpp
    src/runtime/core/WatchdogWin64.cpp
    src/runtime/core/WatchdogPreemptWin64.cpp
    src/runtime/core/SchedulerBootstrap.cpp
    src/runtime/core/SchedulerEngine.cpp
    src/runtime/core/SchedulerExecution.cpp
    src/runtime/telemetry/SchedulerTelemetry.cpp
    src/runtime/core/NumaCluster.cpp
    src/runtime/ipc/ProcessGroup.cpp
    src/runtime/ipc/CartesianTorusMesh.cpp
    src/runtime/arch/gnulinux64/switch_gnulinux64.S
)

FLAGS=(-std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD "${INCLUDE_DIRS[@]}" -fno-rtti -fno-stack-protector -fno-tree-loop-distribute-patterns -pthread)
LIBS=(-lpthread -lrt -ldl)

mkdir -p build/linux/guide
mapfile -t STEPS < <(find docs/guide -maxdepth 1 -name 'step*.cpp' | sort)

if [[ ${#STEPS[@]} -ne 19 ]]; then
    FAILS+=("Expected 19 tutorial steps, found ${#STEPS[@]}")
fi

for step_file in "${STEPS[@]}"; do
    base=$(basename "$step_file" .cpp)
    echo "[Guide] ${base}.cpp..."
    exe="build/linux/guide/$base"

    if ! "$CXX" "${FLAGS[@]}" "${RUNTIME_SOURCES[@]}" "$step_file" "${LIBS[@]}" -o "$exe" >/dev/null 2>&1; then
        FAILS+=("Compile failed: ${base}.cpp")
        continue
    fi

    out=$("./$exe" 2>&1)
    rc=$?
    if [[ $rc -ne 0 ]] || ! grep -Fq "OK:" <<< "$out"; then
        FAILS+=("Runtime/output check failed: ${base}.cpp (rc=$rc)")
    else
        ((PASSED++))
    fi
done

# 4. Print Final Verification Summary
echo ""
echo "==================== SUMMARY ===================="
echo "Passed Checks: $PASSED / 32"

if [[ ${#FAILS[@]} -eq 0 ]]; then
    echo "VERDICT: FLYING SHIT - Zero faults, all 32 expected values and traps verified on Linux!"
    exit 0
else
    echo "VERDICT: FAULTS HAPPENED (${#FAILS[@]} failure(s)):"
    for f in "${FAILS[@]}"; do
        echo "  - $f"
    done
    exit 1
fi
