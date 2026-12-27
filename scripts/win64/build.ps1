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

param(
    [ValidateSet("debug", "release", "release-pure", "overflow", "heapoverflow", "doublefree", "example", "select-example", "isolated-example", "market-example", "navier-stokes", "kolmogorov-hpc", "unit")]
    [string]$Config = "debug",
    [switch]$Run
)

$ErrorActionPreference = "Stop"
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
    "src/runtime/arch/win64/OsAPIWin64Net.cpp",
    "src/runtime/arch/win64/OsAPIWin64Rio.cpp",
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
    "examples/navier_stokes/NavierStokesMain.cpp",
    "examples/kolmogorov_hpc/KolmogorovHalos.cpp",
    "examples/kolmogorov_hpc/KolmogorovVelComplete.cpp",
    "examples/kolmogorov_hpc/KolmogorovPressureHalos.cpp",
    "examples/kolmogorov_hpc/KolmogorovKernels.cpp",
    "examples/kolmogorov_hpc/KolmogorovWorker.cpp",
    "examples/kolmogorov_hpc/KolmogorovRankRunner.cpp",
    "examples/kolmogorov_hpc/KolmogorovMain.cpp"
)

$excludeList = "OsAPI,OsAPIWin64Memory,OsAPIWin64Thread,OsAPIWin64Sync,OsAPIWin64Ipc,OsAPIWin64Net,OsAPIWin64Rio,Win32ABI,Win32NetABI,Win64NetInternal,ExceptionABI,CrtStubs,SlabAllocator,TaskAndWorker,TaskMutex,TaskSync,TaskChannel,TaskChannelQueue,TaskChannelBlocking,TaskChannelSelect,ProcessGroup,SharedRingChannel,NetRingChannel,CartesianTorusMesh,BinomialTreeReduce,KolmogorovCli,SchedulingDiscipline,TriangularQueue,WatchdogWin64,WatchdogPreemptWin64,SchedulerBootstrap,SchedulerEngine,SchedulerExecution,SchedulerTelemetry,NumaCluster,ConsoleLogger,switch_win64"

$baseFlags = @("-std=c++20", "-mcx16", "-Wall", "-Wextra") + $includeDirs + @("-fno-rtti", "-fno-stack-protector", "-fno-tree-loop-distribute-patterns", "-nostdlib", "-Wl,-e,mainCRTStartup")
$libs      = @("-lsupc++", "-lgcc_s", "-lgcc", "-lkernel32", "-lntdll", "-lsynchronization", "-lws2_32")

$sources = $runtimeSources + $testSources

switch ($Config) {
    "unit" {
        $outDir    = "build\unit"
        $outExe    = "build/unit/unit_tests.exe"
        $sources   = $runtimeSources + @("tests/unit/TestMemoryAndCrt.cpp", "tests/unit/TestQueuesAndDisciplines.cpp", "tests/unit/TestSchedulerCore.cpp", "tests/unit/TestSyncAndChannels.cpp", "tests/unit/TestIpcAndMesh.cpp", "tests/unit/TestOsApiAndTelemetry.cpp", "tests/unit/UnitTestMain.cpp")
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
    "debug" {
        $outDir    = "build\debug"
        $outExe    = "build/debug/scheduler.exe"
        $modeFlags = @("-g", "-O0", "-finstrument-functions", "-finstrument-functions-exclude-file-list=$excludeList")
    }
    "release" {
        $outDir    = "build\release"
        $outExe    = "build/release/scheduler.exe"
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DRELEASE_BENCHMARK", "-fno-omit-frame-pointer", "-fno-strict-aliasing", "-finstrument-functions", "-finstrument-functions-exclude-file-list=$excludeList")
    }
    "release-pure" {
        $outDir    = "build\release-pure"
        $outExe    = "build/release-pure/scheduler.exe"
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DRELEASE_BENCHMARK", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
    "overflow" {
        $outDir    = "build\fault"
        $outExe    = "build/fault/overflow.exe"
        $modeFlags = @("-g", "-O0", "-DTEST_STACK_OVERFLOW", "-DPURE_SAFEPOINT_BUILD")
    }
    "heapoverflow" {
        $outDir    = "build\fault"
        $outExe    = "build/fault/heapoverflow.exe"
        $modeFlags = @("-g", "-O0", "-DTEST_HEAP_OVERFLOW", "-DPURE_SAFEPOINT_BUILD")
    }
    "doublefree" {
        $outDir    = "build\fault"
        $outExe    = "build/fault/doublefree.exe"
        $modeFlags = @("-g", "-O0", "-DTEST_DOUBLE_FREE", "-DPURE_SAFEPOINT_BUILD")
    }
    "example" {
        $outDir    = "build\examples"
        $outExe    = "build/examples/basic_usage.exe"
        $sources   = $runtimeSources + @("examples/basic_usage/BasicUsage.cpp")
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
    "select-example" {
        $outDir    = "build\examples"
        $outExe    = "build/examples/select_cancellation.exe"
        $sources   = $runtimeSources + @("examples/select_cancellation/SelectCancellationTasks.cpp", "examples/select_cancellation/SelectCancellation.cpp")
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
    "isolated-example" {
        $outDir    = "build\examples"
        $outExe    = "build/examples/isolated_groups.exe"
        $sources   = $runtimeSources + @("examples/isolated_groups/IsolatedGroups.cpp")
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
    "market-example" {
        $outDir    = "build\examples"
        $outExe    = "build/examples/local_market.exe"
        $sources   = $runtimeSources + @("examples/local_market/LocalMarketServices.cpp", "examples/local_market/LocalMarketShopTasks.cpp", "examples/local_market/LocalMarketShopFloor.cpp", "examples/local_market/LocalMarketMain.cpp")
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
    "navier-stokes" {
        $outDir    = "build\examples"
        $outExe    = "build/examples/navier_stokes.exe"
        $sources   = $runtimeSources + @("examples/navier_stokes/NavierStokesWeno5Kernels.cpp", "examples/navier_stokes/NavierStokesMgLevels.cpp", "examples/navier_stokes/NavierStokesProjection.cpp", "examples/navier_stokes/NavierStokesWorker.cpp", "examples/navier_stokes/NavierStokesMain.cpp")
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
    "kolmogorov-hpc" {
        $outDir    = "build\examples"
        $outExe    = "build/examples/kolmogorov_hpc.exe"
        $sources   = $runtimeSources + @("examples/kolmogorov_hpc/KolmogorovHalos.cpp", "examples/kolmogorov_hpc/KolmogorovVelComplete.cpp", "examples/kolmogorov_hpc/KolmogorovPressureHalos.cpp", "examples/kolmogorov_hpc/KolmogorovKernels.cpp", "examples/kolmogorov_hpc/KolmogorovWorker.cpp", "examples/kolmogorov_hpc/KolmogorovRankRunner.cpp", "examples/kolmogorov_hpc/KolmogorovMain.cpp")
        $modeFlags = @("-O2", "-s", "-DNDEBUG", "-DPURE_SAFEPOINT_BUILD", "-fno-omit-frame-pointer", "-fno-strict-aliasing")
    }
}

$workspaceRoot = (Get-Location).Path
$compileFlags  = @($gpp, "-c") + $baseFlags + $modeFlags
$allCppSources = $runtimeSources + $testSources + $exampleSources
$compileDb     = foreach ($src in $allCppSources) {
    if ($src -like "*.cpp") {
        $absFile = Join-Path $workspaceRoot ($src -replace '/', '\')
        [ordered]@{
            directory = $workspaceRoot
            file      = $absFile
            arguments = $compileFlags + @($absFile)
        }
    }
}
$compileDb | ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 (Join-Path $workspaceRoot "compile_commands.json")

New-Item -ItemType Directory -Force -Path $outDir | Out-Null
& $gpp @baseFlags @modeFlags @sources @libs -o $outExe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Run) {
    & ".\$outExe"
    Write-Host ("Exit Code: 0x{0:X}" -f $LASTEXITCODE)
}
