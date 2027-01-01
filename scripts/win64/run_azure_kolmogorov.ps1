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
#
# Standalone Azure CLI Cluster Test & Evaluation Orchestrator.
# Scale Presets:
#   - Quick Smoke Test (2x2 = 4 VMs):        -Px 2  -Py 2  -Nx 512   -Ny 512   -Steps 200
#   - 15-VM ~15-Min Run (3x5 = 15 VMs):      -Px 3  -Py 5  -Nx 1920  -Ny 1920  -Steps 12800
#   - 1000-VM ~15-Min Run (25x40 = 1000 VMs):-Px 25 -Py 40 -Nx 16000 -Ny 16000 -Steps 12800

param(
    [int]$Px = 2,
    [int]$Py = 2,
    [int]$Nx = 512,
    [int]$Ny = 512,
    [int]$Steps = 200,
    [int]$MaxSec = 0,
    [int]$Workers = 0,
    [string]$Location = "polandcentral",
    [string]$VmSize = "Standard_D4s_v5",
    [string]$AdminUser = "azureuser",
    [string]$SshKeyPath = "$env:USERPROFILE\.ssh\id_rsa.pub",
    [string]$RepoUrl = ("https://github.com/KSorudeykin/Relevance_Core"),
    [string]$Branch = "main",
    [int]$ProvisionBatchSize = 25,
    [switch]$KeepResources
)

$ErrorActionPreference = "Stop"

. (Join-Path $PSScriptRoot "azure_cluster_provision.ps1")
. (Join-Path $PSScriptRoot "azure_cluster_build.ps1")

$rankCount = $Px * $Py
if ($rankCount -lt 2) {
    throw "Px ($Px) * Py ($Py) must be >= 2 for distributed cluster execution."
}
if (($Nx % $Px) -ne 0 -or ($Ny % $Py) -ne 0) {
    throw "Global grid (${Nx}x${Ny}) must be evenly divisible by topology (${Px}x${Py})."
}
if (-not (Test-Path $SshKeyPath)) {
    throw "SSH public key not found at '$SshKeyPath'. Generate one via 'ssh-keygen -t rsa -b 4096' first."
}

$runId         = Get-Date -Format "yyyyMMdd_HHmmss"
$resourceGroup = "rg-relevance-hpc-$runId"
$logDir        = Join-Path (Get-Location).Path "build\azure_logs\$runId"

New-Item -ItemType Directory -Force -Path $logDir | Out-Null

$sshOpts = @(
    "-o", "StrictHostKeyChecking=no",
    "-o", "UserKnownHostsFile=/dev/null",
    "-o", "LogLevel=ERROR",
    "-o", "ConnectTimeout=10"
)

Write-Host "==================================================================" -ForegroundColor Cyan
Write-Host " Azure HPC Cluster Test: ${Px}x${Py} ($rankCount VMs) | Grid: ${Nx}x${Ny} | Steps: $Steps | MaxSec: $MaxSec" -ForegroundColor Cyan
Write-Host " Resource Group: $resourceGroup | Logs: $logDir" -ForegroundColor Cyan
Write-Host "==================================================================" -ForegroundColor Cyan

try {
    # Stage 1: Provision ephemeral Resource Group, network, and Px*Py VMs
    $nodes = New-AzureHpcClusterNodes `
        -ResourceGroup $resourceGroup `
        -Location $Location `
        -RankCount $rankCount `
        -VmSize $VmSize `
        -AdminUser $AdminUser `
        -SshKeyPath $SshKeyPath `
        -BatchSize $ProvisionBatchSize

    # Stage 2: Checkout & compile across all VMs (strict compilation gate)
    Invoke-AzureClusterCompilationGate `
        -Nodes $nodes `
        -AdminUser $AdminUser `
        -SshOpts $sshOpts `
        -RepoUrl $RepoUrl `
        -Branch $Branch `
        -LogDir $logDir

    # Stage 3: Launch managed Px x Py distributed computation with live progress streaming
    $computeStart = Get-Date
    $computeSw    = [System.Diagnostics.Stopwatch]::StartNew()
    Write-Host ("`n[Stage 3/4] [{0}] Running {1}x{2} ({3}-Rank) Kolmogorov Cluster ({4}x{5}, Steps={6}, MaxSec={7}, Workers={8})..." -f $computeStart.ToString("yyyy-MM-dd HH:mm:ss"), $Px, $Py, $rankCount, $Nx, $Ny, $Steps, $MaxSec, $Workers) -ForegroundColor Cyan

    $runJobs = @()
    for ($r = 0; $r -lt $rankCount; $r++) {
        $tx = $r % $Px
        $ty = [math]::Floor($r / $Px)

        $northTy  = ($ty + 1) % $Py
        $northIdx = ($northTy * $Px) + $tx

        $eastTx   = ($tx + 1) % $Px
        $eastIdx  = ($ty * $Px) + $eastTx

        $parentIdx = $r -band ($r - 1)

        $northIp  = $nodes[$northIdx].PrivateIp
        $eastIp   = $nodes[$eastIdx].PrivateIp
        $parentIp = $nodes[$parentIdx].PrivateIp

        $target    = "${AdminUser}@$($nodes[$r].PublicIp)"
        $vmName    = $nodes[$r].VmName
        $remoteRun = "stdbuf -oL -eL ~/Relevance_Core/build/linux/examples/kolmogorov_hpc --rank=$r --ranks=$rankCount --px=$Px --py=$Py --nx=$Nx --ny=$Ny --steps=$Steps --max-sec=$MaxSec --workers=$Workers --north-ip=$northIp --east-ip=$eastIp --parent-ip=$parentIp"

        $runJobs += Start-Job -ScriptBlock {
            param($RankId, $Vm, $Tgt, $Opts, $Cmd)
            $lines = New-Object System.Collections.Generic.List[string]
            & ssh @Opts $Tgt $Cmd 2>&1 | ForEach-Object {
                $line = $_.ToString()
                $lines.Add($line)
                Write-Output $line
            }
            [PSCustomObject]@{
                __IsSummary = $true
                RankId      = $RankId
                VmName      = $Vm
                ExitCode    = $LASTEXITCODE
                Output      = ($lines -join "`n")
            }
        } -ArgumentList $r, $vmName, $target, $sshOpts, $remoteRun
    }

    $runResults = @()
    $heartbeatTick = 0
    while ($runJobs.Count -gt 0) {
        $stillRunning = @()
        foreach ($job in $runJobs) {
            $items = Receive-Job -Job $job
            foreach ($item in $items) {
                if ($null -ne $item -and $item.PSObject.Properties['__IsSummary']) {
                    $runResults += $item
                }
                elseif ($null -ne $item) {
                    Write-Host $item
                }
            }

            if ($job.State -eq "Running" -or $job.State -eq "NotStarted") {
                $stillRunning += $job
            }
            else {
                Remove-Job -Job $job -Force
            }
        }

        $runJobs = $stillRunning
        if ($runJobs.Count -gt 0) {
            Start-Sleep -Seconds 2
            $heartbeatTick += 2
            if (($heartbeatTick % 30) -eq 0) {
                Write-Host ("  [Cluster Heartbeat] Elapsed: {0:N0}s | Active VMs remaining: {1} / {2}" -f $computeSw.Elapsed.TotalSeconds, $runJobs.Count, $rankCount) -ForegroundColor DarkCyan
            }
        }
    }

    $computeSw.Stop()
    $computeEnd = Get-Date
    Write-Host ("  [{0}] Distributed computation finished in {1:N2}s." -f $computeEnd.ToString("yyyy-MM-dd HH:mm:ss"), $computeSw.Elapsed.TotalSeconds) -ForegroundColor Cyan

    # Stage 4: Collect logs & evaluate cluster results
    Write-Host "`n[Stage 4/4] Collecting node logs and evaluating cluster output..." -ForegroundColor Cyan

    foreach ($res in $runResults) {
        $runLogPath = Join-Path $logDir "run_rank_$($res.RankId).log"
        Set-Content -Path $runLogPath -Value $res.Output -Encoding UTF8
    }

    $runResults  = $runResults | Sort-Object RankId
    $failedRanks = @($runResults | Where-Object { $_.ExitCode -ne 0 })
    $rank0Output = ($runResults | Where-Object { $_.RankId -eq 0 }).Output

    Write-Host "`n==================== RANK 0 GLOBAL OUTPUT ====================" -ForegroundColor Green
    Write-Host $rank0Output

    $hasSummary = ($rank0Output -match 'Distributed Kolmogorov Turbulence \(')
    [uint64]$keVal  = 0
    [uint64]$ensVal = 0
    if ($rank0Output -match 'Global Kinetic Energy \(x10\^6\):\s*(\d+)\s*\|\s*Global Enstrophy Omega \(x10\^6\):\s*(\d+)') {
        $keVal  = [uint64]$Matches[1]
        $ensVal = [uint64]$Matches[2]
    }

    $nanOverflowSentinel = [uint64]9223372036854775808
    $physicsValid = ($hasSummary -and $keVal -gt 0 -and $ensVal -gt 0 -and $keVal -ne $nanOverflowSentinel -and $ensVal -ne $nanOverflowSentinel)

    Write-Host "`n==================== EVALUATION SUMMARY ====================" -ForegroundColor Cyan
    Write-Host "Topology & Grid     : ${Px}x${Py} ($rankCount VMs) | Global ${Nx}x${Ny} | Steps=$Steps | MaxSec=$MaxSec"
    Write-Host "Compute Wall Time   : $([math]::Round($computeSw.Elapsed.TotalSeconds, 2)) s"
    Write-Host "Logs Directory      : $logDir"
    Write-Host "Rank Exit Status    : $($rankCount - $failedRanks.Count) / $rankCount succeeded"
    Write-Host "Kinetic Energy x10^6: $keVal"
    Write-Host "Enstrophy x10^6     : $ensVal"

    if ($failedRanks.Count -gt 0 -or -not $physicsValid) {
        foreach ($fr in $failedRanks) {
            Write-Host "`n--- FAILED RANK $($fr.RankId) ($($fr.VmName) | Exit: $($fr.ExitCode)) ---" -ForegroundColor Red
            Write-Host $fr.Output -ForegroundColor Red
        }
        throw "Cluster evaluation failed (PhysicsValid=$physicsValid)."
    }

    Write-Host "VERDICT             : FLYING SHIT - All $rankCount Azure nodes compiled, coupled, and reduced cleanly!" -ForegroundColor Green
}
finally {
    Remove-AzureHpcClusterResources -ResourceGroup $resourceGroup -KeepResources:$KeepResources
}
