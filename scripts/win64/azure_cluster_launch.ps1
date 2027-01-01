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
    [int]$Px = 3,
    [int]$Py = 5,
    [int]$Nx = 1920,
    [int]$Ny = 1920,
    [int]$Steps = 12800,
    [int]$Workers = 0,
    [string]$Location = "polandcentral",
    [string]$VmSize = "Standard_D4s_v5",
    [string]$TenantId = "1767d2f8-3ce0-4094-b895-340528c33f04",
    [switch]$UseDeviceCode,
    [string]$ServicePrincipalId = "",
    [string]$ServicePrincipalSecret = "",
    [string]$RepoUrl = "https://github.com/KSorudeykin/Relevance_Core",
    [string]$Branch = "main",
    [switch]$KeepResources
)

$ErrorActionPreference = "Stop"

# 1. Locate or install Azure CLI (az) and attach to current session PATH
$azDirs = @(
    "C:\Program Files\Microsoft SDKs\Azure\CLI2\wbin",
    "C:\Program Files (x86)\Microsoft SDKs\Azure\CLI2\wbin"
)

$azCmd = Get-Command az -ErrorAction SilentlyContinue
if ($null -eq $azCmd) {
    $foundDir = $azDirs | Where-Object { Test-Path (Join-Path $_ "az.cmd") } | Select-Object -First 1

    if ($null -eq $foundDir) {
        Write-Host "=== [1/4] Azure CLI not found. Installing Microsoft.AzureCLI... ===" -ForegroundColor Cyan
        $wingetCmd = Get-Command winget -ErrorAction SilentlyContinue
        if ($null -ne $wingetCmd) {
            $ErrorActionPreference = "Continue"
            winget install --exact --id Microsoft.AzureCLI --accept-source-agreements --accept-package-agreements
            $ErrorActionPreference = "Stop"
        }

        $foundDir = $azDirs | Where-Object { Test-Path (Join-Path $_ "az.cmd") } | Select-Object -First 1
        if ($null -eq $foundDir) {
            Write-Host "Downloading official Azure CLI 64-bit MSI installer..." -ForegroundColor Yellow
            $msiPath = Join-Path $env:TEMP "AzureCLI.msi"
            Invoke-WebRequest -Uri "https://aka.ms" -OutFile $msiPath
            Start-Process msiexec.exe -Wait -ArgumentList "/I `"$msiPath`" /quiet"
            Remove-Item $msiPath -ErrorAction SilentlyContinue
            $foundDir = $azDirs | Where-Object { Test-Path (Join-Path $_ "az.cmd") } | Select-Object -First 1
        }
    }

    if ($null -eq $foundDir) {
        throw "Failed to install Azure CLI automatically. Please install from https://aka.ms"
    }

    $env:PATH = "$foundDir;$env:PATH"
}

# 2. Verify live MFA / 2FA Azure Resource Manager token (re-authenticates automatically if expired)
Write-Host "=== [2/4] Verifying Azure MFA / 2FA session (Tenant: $TenantId)... ===" -ForegroundColor Cyan

$ErrorActionPreference = "Continue"
$null = & az account get-access-token --tenant $TenantId --resource "https://azure.com" --output none 2>&1
$tokenCode = $LASTEXITCODE
$ErrorActionPreference = "Stop"

if ($tokenCode -ne 0) {
    if (-not [string]::IsNullOrWhiteSpace($ServicePrincipalId) -and -not [string]::IsNullOrWhiteSpace($ServicePrincipalSecret)) {
        Write-Host "Authenticating non-interactively via Service Principal..." -ForegroundColor Yellow
        $ErrorActionPreference = "Continue"
        & az login --service-principal --username $ServicePrincipalId --password $ServicePrincipalSecret --tenant $TenantId --output none
        $loginCode = $LASTEXITCODE
        $ErrorActionPreference = "Stop"

        if ($loginCode -ne 0) {
            throw "Service Principal login failed."
        }
    }
    else {
        Write-Host "MFA / 2FA authentication required. Please complete two-factor verification..." -ForegroundColor Yellow
        $loginArgs = @("login", "--tenant", $TenantId)
        if ($UseDeviceCode) {
            $loginArgs += "--use-device-code"
        }

        $ErrorActionPreference = "Continue"
        & az @loginArgs
        $loginCode = $LASTEXITCODE
        $ErrorActionPreference = "Stop"

        if ($loginCode -ne 0 -and -not $UseDeviceCode) {
            Write-Host "Interactive browser MFA did not complete. Falling back to device-code 2FA..." -ForegroundColor Yellow
            $ErrorActionPreference = "Continue"
            & az login --tenant $TenantId --use-device-code
            $loginCode = $LASTEXITCODE
            $ErrorActionPreference = "Stop"
        }

        if ($loginCode -ne 0) {
            throw "Azure 2FA / MFA login failed."
        }
    }
}

$subName = (& az account show --query "name" -o tsv).Trim()
Write-Host "  Authenticated Subscription (2FA Verified): $subName" -ForegroundColor Green

# 3. Ensure local SSH keypair exists for VM provisioning & orchestration
$sshDir     = Join-Path $env:USERPROFILE ".ssh"
$sshPrivKey = Join-Path $sshDir "id_rsa"
$sshPubKey  = Join-Path $sshDir "id_rsa.pub"

if (-not (Test-Path $sshPubKey)) {
    Write-Host "=== [3/4] Generating SSH keypair at $sshPrivKey... ===" -ForegroundColor Cyan
    New-Item -ItemType Directory -Force -Path $sshDir | Out-Null
    & ssh-keygen -t rsa -b 4096 -f $sshPrivKey -N '""' | Out-Null
    if (-not (Test-Path $sshPubKey)) {
        throw "Failed to generate SSH keypair at '$sshPubKey'."
    }
}

# 4. Launch the ephemeral Azure HPC cluster test & evaluation orchestrator
Write-Host "=== [4/4] Launching Azure Kolmogorov Cluster (${Px}x${Py} VMs, ${Nx}x${Ny}, Steps=$Steps)... ===" -ForegroundColor Cyan

$clusterScript = Join-Path $PSScriptRoot "run_azure_kolmogorov.ps1"
& $clusterScript `
    -Px $Px `
    -Py $Py `
    -Nx $Nx `
    -Ny $Ny `
    -Steps $Steps `
    -Workers $Workers `
    -Location $Location `
    -VmSize $VmSize `
    -SshKeyPath $sshPubKey `
    -RepoUrl $RepoUrl `
    -Branch $Branch `
    -KeepResources:$KeepResources
