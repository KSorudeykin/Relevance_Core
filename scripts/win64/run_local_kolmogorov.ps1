# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Runs a parameterized local multi-rank 2D Cartesian Torus Kolmogorov test over loopback (127.0.0.1)
# using the exact same CLI contract as distributed multi-node cluster runs.

param(
    [int]$Px = 2,
    [int]$Py = 2,
    [int]$Nx = 256,
    [int]$Ny = 256,
    [int]$Steps = 12,
    [int]$Workers = 2,
    [int]$MaxSec = 0,
    [int]$TimeoutSec = 300,
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$rankCount = $Px * $Py
if ($rankCount -lt 1) {
    throw "Px ($Px) * Py ($Py) must be >= 1."
}
if (($Nx % $Px) -ne 0 -or ($Ny % $Py) -ne 0) {
    throw "Global grid (${Nx}x${Ny}) must be evenly divisible by topology (${Px}x${Py})."
}

if (-not $SkipBuild) {
    Write-Host "=== Building kolmogorov-hpc (Release -O2) ===" -ForegroundColor Cyan
    & (Join-Path $PSScriptRoot "build.ps1") -Config kolmogorov-hpc
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed with exit code $LASTEXITCODE"
    }
}

$exePath = Join-Path (Get-Location).Path "build\examples\kolmogorov_hpc.exe"
if (-not (Test-Path $exePath)) {
    throw "Executable not found at '$exePath'."
}

$startTime = Get-Date
$sw = [System.Diagnostics.Stopwatch]::StartNew()
Write-Host ("=== [{0}] Launching Local {1}x{2} ({3}-Rank) Kolmogorov Cluster ({4}x{5}, Steps={6}, MaxSec={7}, Workers/Rank={8}) ===" -f $startTime.ToString("yyyy-MM-dd HH:mm:ss"), $Px, $Py, $rankCount, $Nx, $Ny, $Steps, $MaxSec, $Workers) -ForegroundColor Cyan

$procs = @()
for ($r = 0; $r -lt $rankCount; $r++) {
    $argString = "--rank=$r --ranks=$rankCount --px=$Px --py=$Py --nx=$Nx --ny=$Ny --steps=$Steps --max-sec=$MaxSec --workers=$Workers --north-ip=127.0.0.1 --east-ip=127.0.0.1 --parent-ip=127.0.0.1"
    $proc = Start-Process -FilePath $exePath -ArgumentList $argString -NoNewWindow -PassThru
    $null = $proc.Handle
    $procs += $proc
}

$timeoutMs = $TimeoutSec * 1000
$failed = 0
for ($r = 0; $r -lt $rankCount; $r++) {
    $p = $procs[$r]
    if (-not $p.WaitForExit($timeoutMs)) {
        $p.Kill()
        Write-Host ("Rank {0} (PID {1}) timed out after {2}s" -f $r, $p.Id, $TimeoutSec) -ForegroundColor Red
        $failed++
    }
    elseif ($p.ExitCode -ne 0) {
        Write-Host ("Rank {0} (PID {1}) failed with exit code 0x{2:X}" -f $r, $p.Id, $p.ExitCode) -ForegroundColor Red
        $failed++
    }
}

$sw.Stop()
$endTime = Get-Date
Write-Host ("=== [{0}] Local Kolmogorov Cluster Complete | Elapsed: {1:N2}s | Active Ranks: {2} | Failed Ranks: {3} ===" -f $endTime.ToString("yyyy-MM-dd HH:mm:ss"), $sw.Elapsed.TotalSeconds, $rankCount, $failed) -ForegroundColor Cyan
exit $failed
