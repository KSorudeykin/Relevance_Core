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
    [string]$Prefix = "rg-relevance-hpc",
    [switch]$Wait
)

$ErrorActionPreference = "Stop"

$azDirs = @(
    "C:\Program Files\Microsoft SDKs\Azure\CLI2\wbin",
    "C:\Program Files (x86)\Microsoft SDKs\Azure\CLI2\wbin"
)

if ($null -eq (Get-Command az -ErrorAction SilentlyContinue)) {
    $foundDir = $azDirs | Where-Object { Test-Path (Join-Path $_ "az.cmd") } | Select-Object -First 1
    if ($null -ne $foundDir) {
        $env:PATH = "$foundDir;$env:PATH"
    }
    else {
        throw "Azure CLI (az) not found on PATH."
    }
}

Write-Host "Scanning for Azure Resource Groups starting with '$Prefix'..." -ForegroundColor Cyan

$groups = @(az group list --query "[?starts_with(name, '$Prefix')].name" -o tsv | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })

if ($groups.Count -eq 0) {
    Write-Host "No active '$Prefix*' Resource Groups found. Zero ongoing Azure charges." -ForegroundColor Green
    exit 0
}

foreach ($rg in $groups) {
    $trimmed = $rg.Trim()
    Write-Host "Deleting Resource Group '$trimmed'..." -ForegroundColor Yellow
    if ($Wait) {
        az group delete --name $trimmed --yes --output none
    }
    else {
        az group delete --name $trimmed --yes --no-wait --output none
    }
}

Write-Host "Triggered deletion for $($groups.Count) Resource Group(s)." -ForegroundColor Green
