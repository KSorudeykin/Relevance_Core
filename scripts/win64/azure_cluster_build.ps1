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

function Invoke-AzureClusterCompilationGate {
    param(
        [object[]]$Nodes,
        [string]$AdminUser,
        [string[]]$SshOpts,
        [string]$RepoUrl,
        [string]$Branch,
        [string]$LogDir
    )

    $rankCount = $Nodes.Count
    Write-Host "`n[Stage 2/4] Checking out '$Branch' and compiling kolmogorov-hpc on all $rankCount VMs..." -ForegroundColor Cyan

    $remoteBuildScript = @"
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
for attempt in 1 2 3 4 5; do
    if sudo apt-get update -qq && sudo apt-get install -y -qq g++ git >/dev/null 2>&1; then
        break
    fi
    sleep 3
done
rm -rf ~/Relevance_Core
git clone --depth 1 --branch $Branch $RepoUrl ~/Relevance_Core
cd ~/Relevance_Core
chmod +x scripts/gnulinux64/*.sh
bash ./scripts/gnulinux64/build.sh kolmogorov-hpc
"@
    $encodedBuildCmd = [Convert]::ToBase64String([System.Text.Encoding]::UTF8.GetBytes(($remoteBuildScript -replace "`r`n", "`n")))

    $buildJobs = @()
    foreach ($node in $Nodes) {
        $target = "${AdminUser}@$($node.PublicIp)"
        $buildJobs += Start-Job -ScriptBlock {
            param($RankId, $Vm, $PubIp, $Tgt, $Opts, $B64Cmd)
            $lastOut  = ""
            $lastCode = 1

            for ($sshTry = 1; $sshTry -le 12; $sshTry++) {
                $out = & ssh @Opts $Tgt "echo $B64Cmd | base64 -d | bash" 2>&1
                $lastCode = $LASTEXITCODE
                $lastOut  = ($out -join "`n")
                if ($lastCode -eq 0 -or $lastOut -notmatch 'Connection refused|Connection timed out|Operation timed out') {
                    break
                }
                Start-Sleep -Seconds 3
            }

            [PSCustomObject]@{
                RankId   = $RankId
                VmName   = $Vm
                PublicIp = $PubIp
                ExitCode = $lastCode
                Output   = $lastOut
            }
        } -ArgumentList $node.RankId, $node.VmName, $node.PublicIp, $target, $SshOpts, $encodedBuildCmd
    }

    Wait-Job -Job $buildJobs | Out-Null

    $compileFailures = @()
    foreach ($job in $buildJobs) {
        $res = Receive-Job -Job $job
        Remove-Job -Job $job

        $compileLogPath = Join-Path $LogDir "compile_rank_$($res.RankId).log"
        Set-Content -Path $compileLogPath -Value $res.Output -Encoding UTF8

        if ($res.ExitCode -ne 0) {
            $compileFailures += $res
        }
    }

    # HARD GATE: Stop immediately if ANY node failed compilation
    if ($compileFailures.Count -gt 0) {
        Write-Host "`n==================== COMPILATION GATE FAILED ====================" -ForegroundColor Red
        Write-Host "ABORTING CLUSTER RUN: $($compileFailures.Count) / $rankCount node(s) failed to compile." -ForegroundColor Red
        foreach ($fail in ($compileFailures | Sort-Object RankId)) {
            Write-Host "`n--- FAILED NODE: $($fail.VmName) (Rank $($fail.RankId) | IP: $($fail.PublicIp) | Exit: $($fail.ExitCode)) ---" -ForegroundColor Yellow
            Write-Host $fail.Output -ForegroundColor Red
        }
        Write-Host "=================================================================" -ForegroundColor Red
        throw "Compilation failed on $($compileFailures.Count) node(s). Cluster execution aborted."
    }

    Write-Host "  Compilation Gate PASSED: All $rankCount / $rankCount nodes built kolmogorov_hpc cleanly." -ForegroundColor Green
}
