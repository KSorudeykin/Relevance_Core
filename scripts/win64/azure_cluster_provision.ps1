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

$script:StatusBarActive = $false
$script:LastStatusPct   = 0
$script:LastStatusMsg   = ""

function Initialize-BottomStatusBar {
    $esc = [char]27
    $h   = $Host.UI.RawUI.WindowSize.Height
    if ($h -ge 6) {
        $script:StatusBarActive = $true
        # Reserve bottom row (row H) and scroll all output inside rows 1 .. H-1
        [Console]::Write("`n${esc}[1;$($h - 1)r${esc}[$($h - 1);1H")
    }
}

function Write-BottomStatusBar {
    param(
        [int]$Percent,
        [string]$Message
    )

    $script:LastStatusPct = $Percent
    $script:LastStatusMsg = $Message

    if (-not $script:StatusBarActive) {
        return
    }

    $esc     = [char]27
    $w       = [math]::Max(40, $Host.UI.RawUI.WindowSize.Width)
    $h       = $Host.UI.RawUI.WindowSize.Height
    $clamped = [math]::Max(0, [math]::Min(100, $Percent))
    $barLen  = 24
    $filled  = [math]::Floor(($clamped * $barLen) / 100)
    $empty   = $barLen - $filled

    $fillStr  = ("#" * $filled)
    $emptyStr = ("-" * $empty)
    $prefix   = " Azure HPC ["
    $suffix   = ("] {0,3}% | {1}" -f $clamped, $Message)
    $usedLen  = $prefix.Length + $barLen + $suffix.Length
    $padRight = if ($w -gt $usedLen) { " " * ($w - $usedLen) } else { "" }

    # Save cursor, pin scroll region 1..H-1, jump to bottom row H, paint colored bar, restore cursor
    $ansi = "${esc}7${esc}[1;$($h - 1)r${esc}[${h};1H" +
            "${esc}[44;97m${prefix}" +
            "${esc}[44;92m${fillStr}" +
            "${esc}[44;36m${emptyStr}" +
            "${esc}[44;97m${suffix}${padRight}${esc}[0m${esc}8"
    [Console]::Write($ansi)
}

function Write-LogLine {
    param(
        [string]$Text,
        [ConsoleColor]$Color = [ConsoleColor]::Gray
    )

    Write-Host $Text -ForegroundColor $Color
    if ($script:StatusBarActive) {
        Write-BottomStatusBar -Percent $script:LastStatusPct -Message $script:LastStatusMsg
    }
}

function Reset-BottomStatusBar {
    if ($script:StatusBarActive) {
        $esc = [char]27
        $h   = $Host.UI.RawUI.WindowSize.Height
        # Reset full scroll region, clear bottom bar row, and place cursor cleanly at bottom
        [Console]::Write("${esc}[r${esc}[${h};1H${esc}[2K")
        $script:StatusBarActive = $false
    }
}

function New-AzureHpcClusterNodes {
    param(
        [string]$ResourceGroup,
        [string]$Location,
        [int]$RankCount,
        [string]$VmSize,
        [string]$AdminUser,
        [string]$SshKeyPath,
        [int]$BatchSize = 25
    )

    $vnetName   = "vnet-relevance-hpc"
    $subnetName = "subnet-hpc"
    $nsgName    = "nsg-relevance-hpc"

    Write-LogLine "`n[Stage 1] Provisioning Azure network & $RankCount VMs ($VmSize in $Location)..." Cyan
    Write-BottomStatusBar -Percent 5 -Message "[Stage 1] Creating Resource Group, VNet, & NSG..."

    az group create --name $ResourceGroup --location $Location --output none
    if ($LASTEXITCODE -ne 0) { throw "Failed to create Resource Group '$ResourceGroup'." }

    az network nsg create --resource-group $ResourceGroup --name $nsgName --location $Location --output none
    az network nsg rule create --resource-group $ResourceGroup --nsg-name $nsgName --name "AllowSSH" `
        --priority 100 --protocol Tcp --destination-port-ranges 22 --access Allow --output none
    az network nsg rule create --resource-group $ResourceGroup --nsg-name $nsgName --name "AllowHpcTorus" `
        --priority 110 --protocol Tcp --destination-port-ranges 51000-55999 --access Allow --output none

    az network vnet create --resource-group $ResourceGroup --name $vnetName `
        --address-prefix 10.10.0.0/16 --subnet-name $subnetName --subnet-prefix 10.10.0.0/20 `
        --network-security-group $nsgName --output none
    if ($LASTEXITCODE -ne 0) { throw "Failed to create VNet '$vnetName'." }

    for ($batchStart = 0; $batchStart -lt $RankCount; $batchStart += $BatchSize) {
        $batchEnd  = [math]::Min($batchStart + $BatchSize, $RankCount)
        $batchJobs = @()

        for ($r = $batchStart; $r -lt $batchEnd; $r++) {
            $vmName = "hpc-rank-$r"
            $batchJobs += Start-Job -ScriptBlock {
                param($Rg, $Vm, $Size, $Vnet, $Subnet, $Nsg, $User, $KeyPath)
                $out = & az vm create `
                    --resource-group $Rg `
                    --name $Vm `
                    --image "Ubuntu2404" `
                    --size $Size `
                    --vnet-name $Vnet `
                    --subnet $Subnet `
                    --nsg $Nsg `
                    --admin-username $User `
                    --ssh-key-values $KeyPath `
                    --public-ip-sku Standard `
                    --output none 2>&1
                [PSCustomObject]@{
                    VmName   = $Vm
                    ExitCode = $LASTEXITCODE
                    Output   = ($out -join "`n")
                }
            } -ArgumentList $ResourceGroup, $vmName, $VmSize, $vnetName, $subnetName, $nsgName, $AdminUser, $SshKeyPath
        }

        Wait-Job -Job $batchJobs | Out-Null
        foreach ($job in $batchJobs) {
            $res = Receive-Job -Job $job
            Remove-Job -Job $job
            if ($res.ExitCode -ne 0) {
                throw "VM provisioning failed for $($res.VmName): $($res.Output)"
            }
        }

        $pct = [math]::Min(25, [math]::Round(($batchEnd / $RankCount) * 25))
        Write-LogLine "  Provisioned VMs $($batchStart + 1) .. $batchEnd / $RankCount"
        Write-BottomStatusBar -Percent $pct -Message "[Stage 1] Provisioned VMs $($batchStart + 1) .. $batchEnd / $RankCount"
    }

    $privateIps = New-Object string[] $RankCount
    $publicIps  = New-Object string[] $RankCount

    $vmNetJson = az vm list-ip-addresses --resource-group $ResourceGroup -o json | ConvertFrom-Json
    foreach ($entry in $vmNetJson) {
        $name = $entry.virtualMachine.name
        if ($name -match '^hpc-rank-(\d+)$') {
            $idx     = [int]$Matches[1]
            $privObj = $entry.virtualMachine.network.privateIpAddresses[0]
            $pubObj  = $entry.virtualMachine.network.publicIpAddresses[0]

            $privateIps[$idx] = if ($privObj -is [string]) { $privObj } else { [string]$privObj.ipAddress }
            $publicIps[$idx]  = if ($pubObj -is [string]) { $pubObj } else { [string]$pubObj.ipAddress }
        }
    }

    $nodes = @()
    for ($r = 0; $r -lt $RankCount; $r++) {
        if ([string]::IsNullOrWhiteSpace($privateIps[$r]) -or [string]::IsNullOrWhiteSpace($publicIps[$r])) {
            throw "Missing IP assignment for hpc-rank-$r."
        }
        $nodes += [PSCustomObject]@{
            RankId    = $r
            VmName    = "hpc-rank-$r"
            PrivateIp = $privateIps[$r].Trim()
            PublicIp  = $publicIps[$r].Trim()
        }
    }

    return $nodes
}

function Remove-AzureHpcClusterResources {
    param(
        [string]$ResourceGroup,
        [switch]$KeepResources
    )

    Reset-BottomStatusBar
    if (-not $KeepResources) {
        Write-Host "`n[Cleanup] Triggering async deletion of Resource Group '$ResourceGroup'..." -ForegroundColor Cyan
        az group delete --name $ResourceGroup --yes --no-wait --output none
        Write-Host "Cleanup initiated. Zero ongoing Azure charges."
    }
    else {
        Write-Host "`n[Cleanup] -KeepResources specified: preserving '$ResourceGroup'." -ForegroundColor Yellow
    }
}
