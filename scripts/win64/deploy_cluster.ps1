# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
# Usage: .\scripts\win64\deploy_cluster.ps1 -SshUser <user> -Px 2 -Py 2 -Nodes @("10.0.0.4","10.0.0.5","10.0.0.6","10.0.0.7")

param(
    [Parameter(Mandatory = $true)]
    [string]$SshUser,

    [Parameter(Mandatory = $true)]
    [int]$Px,

    [Parameter(Mandatory = $true)]
    [int]$Py,

    [Parameter(Mandatory = $true)]
    [string[]]$Nodes,

    [string]$RemoteBin = "Relevance_Core/build/examples/kolmogorov_hpc.exe"
)

$ErrorActionPreference = "Stop"

$rankCount = $Nodes.Count
if (($Px * $Py) -ne $rankCount) {
    Write-Error "Error: Px ($Px) * Py ($Py) must equal node count ($rankCount)"
    exit 1
}

Write-Host "=== Launching ${Px}x${Py} ($rankCount-Rank) 2D Cartesian Torus Cluster ==="

$jobs = @()
for ($r = 0; $r -lt $rankCount; $r++) {
    $tx = $r % $Px
    $ty = [math]::Floor($r / $Px)

    $northTy  = ($ty + 1) % $Py
    $northIdx = ($northTy * $Px) + $tx

    $eastTx   = ($tx + 1) % $Px
    $eastIdx  = ($ty * $Px) + $eastTx

    $parentIdx = $r -band ($r - 1)

    $nodeIp   = $Nodes[$r]
    $northIp  = $Nodes[$northIdx]
    $eastIp   = $Nodes[$eastIdx]
    $parentIp = $Nodes[$parentIdx]

    Write-Host "  -> Rank $r ($tx,$ty) on $nodeIp (North: $northIp | East: $eastIp | Tree Parent: $parentIp)"

    $remoteCmd = "$RemoteBin --rank=$r --ranks=$rankCount --px=$Px --py=$Py --north-ip=$northIp --east-ip=$eastIp --parent-ip=$parentIp"
    $target    = "${SshUser}@${nodeIp}"

    $jobs += Start-Job -ScriptBlock {
        param($Tgt, $Cmd)
        & ssh -o StrictHostKeyChecking=no $Tgt $Cmd
        exit $LASTEXITCODE
    } -ArgumentList $target, $remoteCmd
}

Wait-Job -Job $jobs | Out-Null

$failed = 0
foreach ($job in $jobs) {
    Receive-Job -Job $job
    if ($job.State -ne "Completed" -or $job.ChildJobs[0].JobStateInfo.Reason -ne $null) {
        $failed++
    }
    Remove-Job -Job $job
}

Write-Host "=== 2D Torus Cluster Run Complete | Failed Ranks: $failed ==="
exit $failed
