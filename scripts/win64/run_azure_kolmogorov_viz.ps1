# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Runs a multi-node Azure Kolmogorov cluster test with per-node binary tile exports,
# downloads all rank tile snapshots via binary-safe SCP, stitches & renders all 4 C++20
# visualizations (BMP + animated GIF89a), and optionally installs/runs ffmpeg for MP4s.

param(
    [ValidateSet("small", "medium", "large")]
    [string]$Preset = "small",
    [ValidateSet("all", "vorticity", "velocity", "pressure", "charts")]
    [string]$Mode = "all",
    [int]$VizStride = 20,
    [int]$Px = 0,
    [int]$Py = 0,
    [int]$Nx = 0,
    [int]$Ny = 0,
    [int]$Steps = 0,
    [int]$MaxSec = 0,
    [string]$Location = "polandcentral",
    [string]$VmSize = "Standard_D4s_v5",
    [string]$AdminUser = "azureuser",
    [string]$SshKeyPath = "$env:USERPROFILE\.ssh\id_rsa.pub",
    [string]$RepoUrl = "https://github.com/KSorudeykin/Relevance_Core",
    [string]$Branch = "main",
    [switch]$AutoInstallFfmpeg,
    [switch]$KeepResources
)

$ErrorActionPreference = "Stop"

. (Join-Path $PSScriptRoot "azure_cluster_provision.ps1")
. (Join-Path $PSScriptRoot "azure_cluster_build.ps1")
. (Join-Path $PSScriptRoot "azure_viz_collect.ps1")

$presets = @{
    "small"  = @{ Px = 2;  Py = 2;  Nx = 512;   Ny = 512;   Steps = 200;   Stride = 20 }
    "medium" = @{ Px = 3;  Py = 5;  Nx = 1920;  Ny = 1920;  Steps = 1200;  Stride = 100 }
    "large"  = @{ Px = 25; Py = 40; Nx = 16000; Ny = 16000; Steps = 1200;  Stride = 100 }
}

$sel = $presets[$Preset]
if ($Px -le 0)    { $Px    = $sel.Px }
if ($Py -le 0)    { $Py    = $sel.Py }
if ($Nx -le 0)    { $Nx    = $sel.Nx }
if ($Ny -le 0)    { $Ny    = $sel.Ny }
if ($Steps -le 0) { $Steps = $sel.Steps }
if (-not $PSBoundParameters.ContainsKey("VizStride")) { $VizStride = $sel.Stride }

$rankCount     = $Px * $Py
$runId         = Get-Date -Format "yyyyMMdd_HHmmss"
$resourceGroup = "rg-relevance-hpc-$runId"
$logDir        = Join-Path (Get-Location).Path "build\azure_logs\$runId"
$tilesDir      = Join-Path $logDir "tiles"
$vizOutDir     = Join-Path $logDir "viz"
New-Item -ItemType Directory -Force -Path $tilesDir, $vizOutDir | Out-Null

$sshOpts = @(
    "-o", "StrictHostKeyChecking=no",
    "-o", "UserKnownHostsFile=/dev/null",
    "-o", "LogLevel=ERROR",
    "-o", "ConnectTimeout=10"
)

try {
    Initialize-BottomStatusBar
    Write-LogLine "=== [0/5] Building native C++20 kolmogorov_viz renderer ===" Cyan
    Write-BottomStatusBar -Percent 2 -Message "[Stage 0/5] Compiling local C++20 kolmogorov_viz..."

    & (Join-Path $PSScriptRoot "build.ps1") -Config kolmogorov-viz
    if ($LASTEXITCODE -ne 0) { throw "Failed to build kolmogorov_viz.exe" }
    Write-LogLine "  Local C++20 kolmogorov_viz built cleanly." Green

    $nodes = New-AzureHpcClusterNodes `
        -ResourceGroup $resourceGroup `
        -Location $Location `
        -RankCount $rankCount `
        -VmSize $VmSize `
        -AdminUser $AdminUser `
        -SshKeyPath $SshKeyPath

    Write-BottomStatusBar -Percent 30 -Message "[Stage 2/5] Compiling kolmogorov-hpc across $rankCount VMs..."
    Invoke-AzureClusterCompilationGate `
        -Nodes $nodes `
        -AdminUser $AdminUser `
        -SshOpts $sshOpts `
        -RepoUrl $RepoUrl `
        -Branch $Branch `
        -LogDir $logDir

    $computeSw = [System.Diagnostics.Stopwatch]::StartNew()
    Write-LogLine "`n[Stage 3/5] Running ${Px}x${Py} ($rankCount-Rank) Kolmogorov Simulation (${Nx}x${Ny}, Steps=$Steps, VizStride=$VizStride)..." Cyan
    Write-BottomStatusBar -Percent 45 -Message "[Stage 3/5] Launching distributed simulation across $rankCount VMs..."

    $runJobs = @()
    for ($r = 0; $r -lt $rankCount; $r++) {
        $tx        = $r % $Px
        $ty        = [math]::Floor($r / $Px)
        $northIdx  = ((($ty + 1) % $Py) * $Px) + $tx
        $eastIdx   = ($ty * $Px) + (($tx + 1) % $Px)
        $parentIdx = $r -band ($r - 1)

        $target    = "${AdminUser}@$($nodes[$r].PublicIp)"
        $remoteRun = "mkdir -p /home/$AdminUser/viz_tiles && stdbuf -oL -eL ~/Relevance_Core/build/linux/examples/kolmogorov_hpc --rank=$r --ranks=$rankCount --px=$Px --py=$Py --nx=$Nx --ny=$Ny --steps=$Steps --max-sec=$MaxSec --viz-dir=/home/$AdminUser/viz_tiles --viz-stride=$VizStride --workers=0 --north-ip=$($nodes[$northIdx].PrivateIp) --east-ip=$($nodes[$eastIdx].PrivateIp) --parent-ip=$($nodes[$parentIdx].PrivateIp)"

        $runJobs += Start-Job -ScriptBlock {
            param($RankId, $Tgt, $Opts, $Cmd)
            $lines = New-Object System.Collections.Generic.List[string]
            & ssh @Opts $Tgt $Cmd 2>&1 | ForEach-Object {
                $line = $_.ToString()
                $lines.Add($line)
                Write-Output $line
            }
            [PSCustomObject]@{
                __IsSummary = $true
                RankId      = $RankId
                ExitCode    = $LASTEXITCODE
                Output      = ($lines -join "`n")
            }
        } -ArgumentList $r, $target, $sshOpts, $remoteRun
    }

    $runResults    = @()
    $lastPct       = 45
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
                    if ($item -match '\[Rank 0 Progress\] Step (\d+) / (\d+)') {
                        $curStep = [int]$Matches[1]
                        $totStep = [int]$Matches[2]
                        $lastPct = 45 + [math]::Round(($curStep / [math]::Max(1, $totStep)) * 30)
                    }
                    Write-LogLine $item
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
            Write-BottomStatusBar -Percent $lastPct -Message ("[Stage 3/5] Simulating... Elapsed: {0:N0}s | Active VMs: {1} / {2}" -f $computeSw.Elapsed.TotalSeconds, $runJobs.Count, $rankCount)
            Start-Sleep -Seconds 2
            $heartbeatTick += 2
            if (($heartbeatTick % 10) -eq 0) {
                Write-LogLine ("  [Cluster Progress] Elapsed: {0:N0}s | Active VMs remaining: {1} / {2}" -f $computeSw.Elapsed.TotalSeconds, $runJobs.Count, $rankCount) DarkCyan
            }
        }
    }

    $computeSw.Stop()
    Write-LogLine ("  Distributed simulation finished in {0:N2}s." -f $computeSw.Elapsed.TotalSeconds) Cyan
    Write-BottomStatusBar -Percent 75 -Message ("[Stage 3/5] Simulation complete in {0:N2}s." -f $computeSw.Elapsed.TotalSeconds)

    foreach ($res in ($runResults | Sort-Object RankId)) {
        Set-Content -Path (Join-Path $logDir "run_rank_$($res.RankId).log") -Value $res.Output -Encoding UTF8
        if ($res.ExitCode -ne 0) {
            throw "Rank $($res.RankId) failed during visualization simulation (Exit=$($res.ExitCode))."
        }
    }

    Receive-AzureClusterVizTiles -Nodes $nodes -AdminUser $AdminUser -SshOpts $sshOpts -TilesDir $tilesDir

    Write-LogLine "`n[Stage 5/5] Stitching global frames & rendering C++20 visualizations (Mode=$Mode)..." Cyan
    Write-BottomStatusBar -Percent 95 -Message "[Stage 5/5] Stitching tiles and encoding BMP / animated GIF89a..."

    $vizOut = & ".\build\examples\kolmogorov_viz.exe" "--tiles-dir=$tilesDir" "--out-dir=$vizOutDir" "--mode=$Mode" 2>&1
    if ($LASTEXITCODE -ne 0) { throw "kolmogorov_viz.exe failed: $vizOut" }
    foreach ($line in $vizOut) {
        Write-LogLine "  $line"
    }

    Write-BottomStatusBar -Percent 100 -Message "[Stage 5/5] All visualizations rendered cleanly!"
    Reset-BottomStatusBar

    Invoke-OptionalFfmpegMp4Encode -VizOutDir $vizOutDir -AutoInstallFfmpeg:$AutoInstallFfmpeg

    Write-Host "`nVERDICT: FLYING SHIT - Multi-node Azure visualizations rendered to $vizOutDir" -ForegroundColor Green
}
finally {
    Remove-AzureHpcClusterResources -ResourceGroup $resourceGroup -KeepResources:$KeepResources
}
