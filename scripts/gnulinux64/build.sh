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

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/build_manifest.sh"

CONFIG="${1:-release-pure}"
RUN_FLAG="${2:-}"
CXX="${CXX:-g++}"

if [[ "$CONFIG" == "kolmogorov-viz" ]]; then
    OUT_DIR="build/linux/examples"
    OUT_EXE="$OUT_DIR/kolmogorov_viz"
    mkdir -p "$OUT_DIR"
    "$CXX" -std=c++20 -O2 -Wall -Wextra -Iexamples/kolmogorov_hpc -Iexamples/kolmogorov_viz \
        examples/kolmogorov_viz/VizStitcher.cpp \
        examples/kolmogorov_viz/VizBmpCodec.cpp \
        examples/kolmogorov_viz/VizGifCodec.cpp \
        examples/kolmogorov_viz/VizFieldPlotters.cpp \
        examples/kolmogorov_viz/VizChartPlotter.cpp \
        examples/kolmogorov_viz/VizMain.cpp \
        -o "$OUT_EXE"
    if [[ "$RUN_FLAG" == "--run" ]]; then
        "./$OUT_EXE"
    fi
    exit 0
fi

BASE_FLAGS=(-std=c++20 -mcx16 -Wall -Wextra "${INCLUDE_DIRS[@]}" -fno-rtti -fno-stack-protector -fno-tree-loop-distribute-patterns -pthread)
LIBS=(-lpthread -lrt -ldl)
SOURCES=("${RUNTIME_SOURCES[@]}" "${TEST_SOURCES[@]}")

case "$CONFIG" in
    unit)
        OUT_DIR="build/linux/unit"
        OUT_EXE="$OUT_DIR/unit_tests"
        SOURCES=("${RUNTIME_SOURCES[@]}" tests/unit/TestMemoryAndCrt.cpp tests/unit/TestQueuesAndDisciplines.cpp tests/unit/TestSchedulerCore.cpp tests/unit/TestSyncAndChannels.cpp tests/unit/TestIpcAndMesh.cpp tests/unit/TestOsApiAndTelemetry.cpp tests/unit/UnitTestMain.cpp)
        MODE_FLAGS=(-O2 -s -DNDEBUG -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    debug)
        OUT_DIR="build/linux/debug"
        OUT_EXE="$OUT_DIR/scheduler"
        MODE_FLAGS=(-g -O0 -finstrument-functions "-finstrument-functions-exclude-file-list=$EXCLUDE_LIST")
        ;;
    release)
        OUT_DIR="build/linux/release"
        OUT_EXE="$OUT_DIR/scheduler"
        MODE_FLAGS=(-O2 -s -DNDEBUG -DRELEASE_BENCHMARK -fno-omit-frame-pointer -fno-strict-aliasing -finstrument-functions "-finstrument-functions-exclude-file-list=$EXCLUDE_LIST")
        ;;
    release-pure)
        OUT_DIR="build/linux/release-pure"
        OUT_EXE="$OUT_DIR/scheduler"
        MODE_FLAGS=(-O2 -s -DNDEBUG -DRELEASE_BENCHMARK -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    overflow)
        OUT_DIR="build/linux/fault"
        OUT_EXE="$OUT_DIR/overflow"
        MODE_FLAGS=(-g -O0 -DTEST_STACK_OVERFLOW -DPURE_SAFEPOINT_BUILD)
        ;;
    heapoverflow)
        OUT_DIR="build/linux/fault"
        OUT_EXE="$OUT_DIR/heapoverflow"
        MODE_FLAGS=(-g -O0 -DTEST_HEAP_OVERFLOW -DPURE_SAFEPOINT_BUILD)
        ;;
    doublefree)
        OUT_DIR="build/linux/fault"
        OUT_EXE="$OUT_DIR/doublefree"
        MODE_FLAGS=(-g -O0 -DTEST_DOUBLE_FREE -DPURE_SAFEPOINT_BUILD)
        ;;
    example)
        OUT_DIR="build/linux/examples"
        OUT_EXE="$OUT_DIR/basic_usage"
        SOURCES=("${RUNTIME_SOURCES[@]}" examples/basic_usage/BasicUsage.cpp)
        MODE_FLAGS=(-O2 -s -DNDEBUG -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    select-example)
        OUT_DIR="build/linux/examples"
        OUT_EXE="$OUT_DIR/select_cancellation"
        SOURCES=("${RUNTIME_SOURCES[@]}" examples/select_cancellation/SelectCancellationTasks.cpp examples/select_cancellation/SelectCancellation.cpp)
        MODE_FLAGS=(-O2 -s -DNDEBUG -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    isolated-example)
        OUT_DIR="build/linux/examples"
        OUT_EXE="$OUT_DIR/isolated_groups"
        SOURCES=("${RUNTIME_SOURCES[@]}" examples/isolated_groups/IsolatedGroups.cpp)
        MODE_FLAGS=(-O2 -s -DNDEBUG -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    market-example)
        OUT_DIR="build/linux/examples"
        OUT_EXE="$OUT_DIR/local_market"
        SOURCES=("${RUNTIME_SOURCES[@]}" examples/local_market/LocalMarketServices.cpp examples/local_market/LocalMarketShopTasks.cpp examples/local_market/LocalMarketShopFloor.cpp examples/local_market/LocalMarketMain.cpp)
        MODE_FLAGS=(-O2 -s -DNDEBUG -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    navier-stokes)
        OUT_DIR="build/linux/examples"
        OUT_EXE="$OUT_DIR/navier_stokes"
        SOURCES=("${RUNTIME_SOURCES[@]}" examples/navier_stokes/NavierStokesWeno5Kernels.cpp examples/navier_stokes/NavierStokesMgLevels.cpp examples/navier_stokes/NavierStokesProjection.cpp examples/navier_stokes/NavierStokesWorker.cpp examples/navier_stokes/NavierStokesMain.cpp)
        MODE_FLAGS=(-O2 -s -DNDEBUG -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    kolmogorov-hpc)
        OUT_DIR="build/linux/examples"
        OUT_EXE="$OUT_DIR/kolmogorov_hpc"
        SOURCES=("${RUNTIME_SOURCES[@]}" "${KOLMOGOROV_SOURCES[@]}")
        MODE_FLAGS=(-O2 -s -DNDEBUG -DPURE_SAFEPOINT_BUILD -fno-omit-frame-pointer -fno-strict-aliasing)
        ;;
    *)
        echo "Usage: $0 {debug|release|release-pure|overflow|heapoverflow|doublefree|example|select-example|isolated-example|market-example|navier-stokes|kolmogorov-hpc|kolmogorov-viz|unit} [--run]"
        exit 1
        ;;
esac

mkdir -p "$OUT_DIR"
"$CXX" "${BASE_FLAGS[@]}" "${MODE_FLAGS[@]}" "${SOURCES[@]}" "${LIBS[@]}" -o "$OUT_EXE"

if [[ "$RUN_FLAG" == "--run" ]]; then
    set +e
    "./$OUT_EXE"
    CODE=$?
    printf "Exit Code: 0x%X\n" "$CODE"
    exit "$CODE"
fi
