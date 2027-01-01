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

INCLUDE_DIRS=(
    -Isrc/runtime/arch
    -Isrc/runtime/arch/gnulinux64
    -Isrc/runtime/core
    -Isrc/runtime/ipc
    -Isrc/runtime/sync
    -Isrc/runtime/telemetry
    -Itests/benchmarks
    -Itests/faults
    -Itests/unit
    -Iexamples/basic_usage
    -Iexamples/select_cancellation
    -Iexamples/local_market
    -Iexamples/navier_stokes
    -Iexamples/kolmogorov_hpc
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

TEST_SOURCES=(
    tests/benchmarks/ChannelBenchmark.cpp
    tests/benchmarks/BenchmarkChannelPhase.cpp
    tests/benchmarks/BenchmarkPreemptPhase.cpp
    tests/benchmarks/BenchmarkDisciplinePhase.cpp
    tests/faults/FaultTests.cpp
    tests/Main.cpp
)

KOLMOGOROV_SOURCES=(
    examples/kolmogorov_hpc/KolmogorovHalos.cpp
    examples/kolmogorov_hpc/KolmogorovVelComplete.cpp
    examples/kolmogorov_hpc/KolmogorovPressureHalos.cpp
    examples/kolmogorov_hpc/KolmogorovAdvection.cpp
    examples/kolmogorov_hpc/KolmogorovProjection.cpp
    examples/kolmogorov_hpc/KolmogorovArena.cpp
    examples/kolmogorov_hpc/KolmogorovDiagnostics.cpp
    examples/kolmogorov_hpc/KolmogorovVizExport.cpp
    examples/kolmogorov_hpc/KolmogorovWorker.cpp
    examples/kolmogorov_hpc/KolmogorovHardware.cpp
    examples/kolmogorov_hpc/KolmogorovReport.cpp
    examples/kolmogorov_hpc/KolmogorovRankRunner.cpp
    examples/kolmogorov_hpc/KolmogorovMain.cpp
)

EXCLUDE_LIST="OsAPI,OsAPIGnuLinux64Memory,OsAPIGnuLinux64Thread,OsAPIGnuLinux64Sync,OsAPIGnuLinux64Ipc,OsAPIGnuLinux64Shm,OsAPIGnuLinux64Net,OsAPIGnuLinux64IoUringSetup,OsAPIGnuLinux64IoUringOps,OsAPIGnuLinux64RdmaInit,OsAPIGnuLinux64RdmaHandshake,OsAPIGnuLinux64RdmaOps,GnuLinuxNetInternal,GnuLinuxRdmaABI,ExceptionABI,SlabAllocator,TaskAndWorker,TaskMutex,TaskSync,TaskChannel,TaskChannelQueue,TaskChannelBlocking,TaskChannelSelect,ProcessGroup,SharedRingChannel,NetRingChannel,CartesianTorusMesh,BinomialTreeReduce,KolmogorovCli,KolmogorovVizExport,SchedulingDiscipline,TriangularQueue,WatchdogWin64,WatchdogPreemptWin64,SchedulerBootstrap,SchedulerEngine,SchedulerExecution,SchedulerTelemetry,NumaCluster,ConsoleLogger,switch_gnulinux64"
