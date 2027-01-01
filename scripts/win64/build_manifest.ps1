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

$gpp = "C:\Users\KS\AppData\Local\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin\g++.exe"

$includeDirs = @(
    "-Isrc/runtime/arch",
    "-Isrc/runtime/arch/win64",
    "-Isrc/runtime/core",
    "-Isrc/runtime/ipc",
    "-Isrc/runtime/sync",
    "-Isrc/runtime/telemetry",
    "-Itests/benchmarks",
    "-Itests/faults",
    "-Itests/unit",
    "-Iexamples/basic_usage",
    "-Iexamples/select_cancellation",
    "-Iexamples/local_market",
    "-Iexamples/navier_stokes",
    "-Iexamples/kolmogorov_hpc"
)

$runtimeSources = @(
    "src/runtime/arch/win64/OsAPIWin64Memory.cpp",
    "src/runtime/arch/win64/OsAPIWin64Thread.cpp",
    "src/runtime/arch/win64/OsAPIWin64Sync.cpp",
    "src/runtime/arch/win64/OsAPIWin64Ipc.cpp",
    "src/runtime/arch/win64/OsAPIWin64File.cpp",
    "src/runtime/arch/win64/OsAPIWin64Net.cpp",
    "src/runtime/arch/win64/OsAPIWin64RioSetup.cpp",
    "src/runtime/arch/win64/OsAPIWin64RioOps.cpp",
    "src/runtime/mem/CrtStubs.cpp",
    "src/runtime/mem/SlabAllocator.cpp",
    "src/runtime/core/TaskAndWorker.cpp",
    "src/runtime/sync/TaskMutex.cpp",
    "src/runtime/sync/TaskSync.cpp",
    "src/runtime/core/SchedulingDiscipline.cpp",
    "src/runtime/core/TriangularQueue.cpp",
    "src/runtime/core/WatchdogWin64.cpp",
    "src/runtime/core/WatchdogPreemptWin64.cpp",
    "src/runtime/core/SchedulerBootstrap.cpp",
    "src/runtime/core/SchedulerEngine.cpp",
    "src/runtime/core/SchedulerExecution.cpp",
    "src/runtime/telemetry/SchedulerTelemetry.cpp",
    "src/runtime/core/NumaCluster.cpp",
    "src/runtime/ipc/ProcessGroup.cpp",
    "src/runtime/ipc/CartesianTorusMesh.cpp",
    "src/runtime/arch/win64/switch_win64.S"
)

$testSources = @(
    "tests/benchmarks/ChannelBenchmark.cpp",
    "tests/benchmarks/BenchmarkChannelPhase.cpp",
    "tests/benchmarks/BenchmarkPreemptPhase.cpp",
    "tests/benchmarks/BenchmarkDisciplinePhase.cpp",
    "tests/faults/FaultTests.cpp",
    "tests/Main.cpp"
)

$unitTestSources = @(
    "tests/unit/TestMemoryAndCrt.cpp",
    "tests/unit/TestQueuesAndDisciplines.cpp",
    "tests/unit/TestSchedulerCore.cpp",
    "tests/unit/TestSyncAndChannels.cpp",
    "tests/unit/TestIpcAndMesh.cpp",
    "tests/unit/TestOsApiAndTelemetry.cpp",
    "tests/unit/UnitTestMain.cpp"
)

$kolmogorovSources = @(
    "examples/kolmogorov_hpc/KolmogorovHalos.cpp",
    "examples/kolmogorov_hpc/KolmogorovVelComplete.cpp",
    "examples/kolmogorov_hpc/KolmogorovPressureHalos.cpp",
    "examples/kolmogorov_hpc/KolmogorovAdvection.cpp",
    "examples/kolmogorov_hpc/KolmogorovProjection.cpp",
    "examples/kolmogorov_hpc/KolmogorovArena.cpp",
    "examples/kolmogorov_hpc/KolmogorovDiagnostics.cpp",
    "examples/kolmogorov_hpc/KolmogorovVizExport.cpp",
    "examples/kolmogorov_hpc/KolmogorovWorker.cpp",
    "examples/kolmogorov_hpc/KolmogorovHardware.cpp",
    "examples/kolmogorov_hpc/KolmogorovReport.cpp",
    "examples/kolmogorov_hpc/KolmogorovRankRunner.cpp",
    "examples/kolmogorov_hpc/KolmogorovMain.cpp"
)

$exampleSources = @(
    "examples/basic_usage/BasicUsage.cpp",
    "examples/select_cancellation/SelectCancellationTasks.cpp",
    "examples/select_cancellation/SelectCancellation.cpp",
    "examples/isolated_groups/IsolatedGroups.cpp",
    "examples/local_market/LocalMarketServices.cpp",
    "examples/local_market/LocalMarketShopTasks.cpp",
    "examples/local_market/LocalMarketShopFloor.cpp",
    "examples/local_market/LocalMarketMain.cpp",
    "examples/navier_stokes/NavierStokesWeno5Kernels.cpp",
    "examples/navier_stokes/NavierStokesMgLevels.cpp",
    "examples/navier_stokes/NavierStokesProjection.cpp",
    "examples/navier_stokes/NavierStokesWorker.cpp",
    "examples/navier_stokes/NavierStokesMain.cpp"
) + $kolmogorovSources

$excludeList = "OsAPI,OsAPIWin64Memory,OsAPIWin64Thread,OsAPIWin64Sync,OsAPIWin64Ipc,OsAPIWin64File,OsAPIWin64Net,OsAPIWin64RioSetup,OsAPIWin64RioOps,Win32ABI,Win32NetABI,Win64NetInternal,ExceptionABI,CrtStubs,SlabAllocator,TaskAndWorker,TaskMutex,TaskSync,TaskChannel,TaskChannelQueue,TaskChannelBlocking,TaskChannelSelect,ProcessGroup,SharedRingChannel,NetRingChannel,CartesianTorusMesh,BinomialTreeReduce,KolmogorovCli,KolmogorovVizExport,SchedulingDiscipline,TriangularQueue,WatchdogWin64,WatchdogPreemptWin64,SchedulerBootstrap,SchedulerEngine,SchedulerExecution,SchedulerTelemetry,NumaCluster,ConsoleLogger,switch_win64"
