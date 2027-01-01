#!/usr/bin/env bash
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

set -euo pipefail

PREFIX="${1:-rg-relevance-hpc}"
WAIT_FLAG="${2:-}"

if ! command -v az >/dev/null 2>&1; then
    echo "Error: Azure CLI (az) not found on PATH." >&2
    exit 1
fi

echo "Scanning for Azure Resource Groups starting with '${PREFIX}'..."
mapfile -t GROUPS < <(az group list --query "[?starts_with(name, '${PREFIX}')].name" -o tsv | tr -d '\r' | sed '/^$/d')

if [[ ${#GROUPS[@]} -eq 0 ]]; then
    echo "No active '${PREFIX}*' Resource Groups found. Zero ongoing Azure charges."
    exit 0
fi

for rg in "${GROUPS[@]}"; do
    echo "Deleting Resource Group '${rg}'..."
    if [[ "$WAIT_FLAG" == "--wait" ]]; then
        az group delete --name "$rg" --yes --output none
    else
        az group delete --name "$rg" --yes --no-wait --output none
    fi
done

echo "Triggered deletion for ${#GROUPS[@]} Resource Group(s)."
