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
    [ValidateSet("debug", "release", "release-pure", "overflow", "heapoverflow", "doublefree", "example", "select-example", "isolated-example", "market-example", "navier-stokes", "kolmogorov-hpc", "kolmogorov-viz", "unit")]
    [string]$Config = "debug",
    [switch]$Run
)

$ErrorActionPreference = "Stop"

. (Join-Path $PSScriptRoot "build_manifest.ps1")

if ($Config -eq "kolmogorov-viz") {
    $outDir = "build\examples"
    $outExe = "build/examples/kolmogorov_viz.exe"
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $vizSources = @(
        "examples/kolmogorov_viz/VizStitcher.cpp",
        "examples/kolmogorov_viz/VizBmpCodec.cpp",
        "examples/kolmogorov_viz/VizGifCodec.cpp",
        "examples/kolmogorov_viz/VizFieldPlotters.cpp",
        "examples/kolmogorov_viz/VizChartPlotter.cpp",
        "examples/kolmogorov_viz/VizMain.cpp"
    )
    & $gpp -std=c++20 -O2 -Wall -Wextra -Iexamples/kolmogorov_hpc -Iexamples/kolmogorov_viz @vizSources -o $outExe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    if ($Run) {
        & ".\$outExe"
        Write-Host ("Exit Code: 0x{0:X}" -f $LASTEXITCODE)
    }
    exit 0
}

$baseFlags = @("-std=c++20", "-mcx16", "-Wall", "-Wextra") + $includeDirs + @("-fno-rtti", "-fno-stack-protector", "-fno-tree-loop-distribute-patterns", "-nostdlib", "-Wl,-e,mainCRTStartup")
$libs      = @("-lsupc++", "-lgcc_s", "-lgcc", "-lkernel32", "-lntdll", "-lsynchronization", "-lws2_32")

$sources = $runtimeSources + $testSources

switch ($Config) {
    "unit" {
        $outDir    = "build\unit"
        $outExe    = "build/unit/unit_tests.exe"
        $sources   = $runtimeSources + $unitTestSources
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
        $sources   = $runtimeSources + $kolmogorovSources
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
