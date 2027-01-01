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

    Write-Host "`n[Stage 1/4] Provisioning Azure network & $RankCount VMs ($VmSize in $Location)..." -ForegroundColor Cyan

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
        Write-Host "  Provisioned VMs $batchStart .. $($batchEnd - 1) / $($RankCount - 1)"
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

    if (-not $KeepResources) {
        Write-Host "`n[Cleanup] Triggering async deletion of Resource Group '$ResourceGroup'..." -ForegroundColor Cyan
        az group delete --name $ResourceGroup --yes --no-wait --output none
        Write-Host "Cleanup initiated. Zero ongoing Azure charges."
    }
    else {
        Write-Host "`n[Cleanup] -KeepResources specified: preserving '$ResourceGroup'." -ForegroundColor Yellow
    }
}
