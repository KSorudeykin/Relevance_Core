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

$ErrorActionPreference = "Continue"

$fails  = @()
$passed = 0

function Test-OutputPatterns {
    param(
        [string]$Text,
        [string[]]$Patterns,
        [string]$Label
    )

    foreach ($Pattern in $Patterns) {
        if ($Text -notmatch [regex]::Escape($Pattern)) {
            $script:fails += "$Label missing expected output: '$Pattern'"
            return $false
        }
    }

    return $true
}

$expectedOutputs = @{
    "unit" = @(
        "Total: 32 | Passed: 32 | Failed: 0"
    )
    "debug" = @(
        "Control Commands Received (Expected 6): 6",
        "Data Packets Received (Expected 4000): 4000",
        "Data Sequence Sum (Expected 2002000): 2002000",
        "Cross-Core Exceptions Verified (Expected 4): 4",
        "Cooperative Safepoint Loops Completed (Expected 8): 8",
        "Mixed-Priority Tasks Completed (Expected 16): 16"
    )
    "release" = @(
        "Control Commands Received (Expected 6): 6",
        "Data Packets Received (Expected 100000): 100000",
        "Data Sequence Sum (Expected 1250050000): 1250050000",
        "Cross-Core Exceptions Verified (Expected 8): 8",
        "Cooperative Safepoint Loops Completed (Expected 16): 16",
        "Mixed-Priority Tasks Completed (Expected 16): 16"
    )
    "release-pure" = @(
        "Control Commands Received (Expected 6): 6",
        "Data Packets Received (Expected 100000): 100000",
        "Data Sequence Sum (Expected 1250050000): 1250050000",
        "Cross-Core Exceptions Verified (Expected 8): 8",
        "Cooperative Safepoint Loops Completed (Expected 16): 16",
        "Mixed-Priority Tasks Completed (Expected 16): 16"
    )
    "example" = @(
        "Accumulated Sum (Expected 250500): 250500"
    )
    "select-example" = @(
        "Cancellation Reason Code (Expected 1 = Timeout): 1"
    )
    "isolated-example" = @(
        "Received isolated sum (Expected 5050) = 5050",
        "All isolated groups finished! Failed groups = 0"
    )
    "market-example" = @(
        "Shop Summary -> Approved: 11 | Rejected: 1 | Revenue (cents): 10500 | Cold-Chain Restocked Units: 30 | Failed Groups: 0"
    )
    "navier-stokes" = @(
        "Grid: 512x512 | Steps: 60 | MG Levels: 8 | Re: 1000 | Workers: 4",
        "Total Fluid Kinetic Energy (x10^6):"
    )
    "kolmogorov-hpc" = @(
        "Distributed Kolmogorov Turbulence (2 Ranks x 256x128 -> 256x256, kf=4):",
        "Cluster Coordinator -> Active Ranks: 2 | Failed Ranks: 0"
    )
}

$targetBinaries = @{
    "unit"             = "build/unit/unit_tests.exe"
    "debug"            = "build/debug/scheduler.exe"
    "release"          = "build/release/scheduler.exe"
    "release-pure"     = "build/release-pure/scheduler.exe"
    "example"          = "build/examples/basic_usage.exe"
    "select-example"   = "build/examples/select_cancellation.exe"
    "isolated-example" = "build/examples/isolated_groups.exe"
    "market-example"   = "build/examples/local_market.exe"
    "navier-stokes"    = "build/examples/navier_stokes.exe"
    "kolmogorov-hpc"   = "build/examples/kolmogorov_hpc.exe"
}

# 1. Verify all 9 standard benchmark, example, & scientific HPC configurations
foreach ($Config in @("unit", "debug", "release", "release-pure", "example", "select-example", "isolated-example", "market-example", "navier-stokes", "kolmogorov-hpc")) {
    Write-Host "[Mode] $Config..."
    .\scripts\win64\build.ps1 -Config $Config | Out-Null

    if ($LASTEXITCODE -ne 0) {
        $fails += "Build failed: $Config (exit code $LASTEXITCODE)"
        continue
    }

    $Output = (& ".\$($targetBinaries[$Config])" 2>&1) -join "`n"
    if ($LASTEXITCODE -ne 0) {
        $fails += "Non-zero exit code for ${Config}: $LASTEXITCODE"
        continue
    }

    if (Test-OutputPatterns -Text $Output -Patterns $expectedOutputs[$Config] -Label $Config) {
        $passed++
    }
}

# 2. Verify all 3 hardware fault-guard traps
$faultTargets = @(
    @{ Name = "overflow";     ExpectedCode = 0x57AC0F10 },
    @{ Name = "heapoverflow"; ExpectedCode = 0x57AC0F10 },
    @{ Name = "doublefree";   ExpectedCode = 0xBADC0DE }
)

foreach ($Fault in $faultTargets) {
    $Name = $Fault.Name
    Write-Host "[Fault Guard] $Name..."
    .\scripts\win64\build.ps1 -Config $Name | Out-Null

    if ($LASTEXITCODE -ne 0) {
        $fails += "Fault build failed: $Name"
        continue
    }

    & ".\build\fault\$Name.exe" | Out-Null
    $ActualCode = $LASTEXITCODE

    if ($ActualCode -ne $Fault.ExpectedCode) {
        $fails += ("Fault guard $Name expected 0x{0:X}, got 0x{1:X}" -f $Fault.ExpectedCode, $ActualCode)
    } else {
        $passed++
    }
}

# 3. Verify all 19 standalone tutorial guide steps
$gpp = (Select-String -Path scripts\win64\build.ps1 -Pattern '\$gpp = "(.*?)"').Matches[0].Groups[1].Value

$includeDirs = @(
    "-Isrc/runtime/arch",
    "-Isrc/runtime/arch/win64",
    "-Isrc/runtime/core",
    "-Isrc/runtime/ipc",
    "-Isrc/runtime/sync",
    "-Isrc/runtime/telemetry"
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

$flags = @("-std=c++20", "-mcx16", "-O2", "-DPURE_SAFEPOINT_BUILD") + $includeDirs + @("-fno-rtti", "-fno-stack-protector", "-fno-tree-loop-distribute-patterns", "-nostdlib", "-Wl,-e,mainCRTStartup")
$libs  = @("-lsupc++", "-lgcc_s", "-lgcc", "-lkernel32", "-lntdll", "-lsynchronization", "-lws2_32")

New-Item -ItemType Directory -Force -Path "build\guide" | Out-Null
$steps = Get-ChildItem -Path "docs\guide\step*.cpp" | Sort-Object Name

if ($steps.Count -ne 19) {
    $fails += "Expected 19 tutorial steps, found $($steps.Count)"
}

foreach ($StepFile in $steps) {
    Write-Host "[Guide] $($StepFile.Name)..."
    $ExePath = "build/guide/$($StepFile.BaseName).exe"

    & $gpp @flags @runtimeSources $StepFile.FullName @libs -o $ExePath 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) {
        $fails += "Compile failed: $($StepFile.Name)"
        continue
    }

    $Output = (& ".\$ExePath" 2>&1) -join "`n"
    if ($LASTEXITCODE -ne 0 -or $Output -notmatch "OK:") {
        $fails += "Runtime/output check failed: $($StepFile.Name)"
    } else {
        $passed++
    }
}

# 4. Print Final Verification Summary
Write-Host "`n==================== SUMMARY ===================="
Write-Host "Passed Checks: $passed / 32"

if ($fails.Count -eq 0) {
    Write-Host "VERDICT: FLYING SHIT - Zero faults, all 32 expected values and traps verified!" -ForegroundColor Green
    exit 0
} else {
    Write-Host "VERDICT: FAULTS HAPPENED ($($fails.Count) failure(s)):" -ForegroundColor Red
    foreach ($Failure in $fails) {
        Write-Host "  - $Failure" -ForegroundColor Red
    }
    exit 1
}
