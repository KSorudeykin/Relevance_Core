#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Helper functions for provisioning and deleting ephemeral Azure HPC clusters.

provision_azure_cluster() {
    local rg="$1"
    local location="$2"
    local rank_count="$3"
    local vm_size="$4"
    local admin_user="$5"
    local ssh_key_path="$6"
    local batch="$7"

    local vnet="vnet-relevance-hpc"
    local subnet="subnet-hpc"
    local nsg="nsg-relevance-hpc"

    echo "[Stage 1/4] Provisioning Azure network & ${rank_count} VMs (${vm_size} in ${location})..."
    az group create --name "$rg" --location "$location" --output none
    az network nsg create --resource-group "$rg" --name "$nsg" --location "$location" --output none
    az network nsg rule create --resource-group "$rg" --nsg-name "$nsg" --name "AllowSSH" \
        --priority 100 --protocol Tcp --destination-port-ranges 22 --access Allow --output none
    az network nsg rule create --resource-group "$rg" --nsg-name "$nsg" --name "AllowHpcTorus" \
        --priority 110 --protocol Tcp --destination-port-ranges 51000-55999 --access Allow --output none
    az network vnet create --resource-group "$rg" --name "$vnet" \
        --address-prefix 10.10.0.0/16 --subnet-name "$subnet" --subnet-prefix 10.10.0.0/20 \
        --network-security-group "$nsg" --output none

    for (( batch_start=0; batch_start<rank_count; batch_start+=batch )); do
        local batch_end=$(( batch_start + batch ))
        if (( batch_end > rank_count )); then batch_end=$rank_count; fi
        local pids=()
        for (( r=batch_start; r<batch_end; r++ )); do
            az vm create \
                --resource-group "$rg" \
                --name "hpc-rank-${r}" \
                --image "Ubuntu2404" \
                --size "$vm_size" \
                --vnet-name "$vnet" \
                --subnet "$subnet" \
                --nsg "$nsg" \
                --admin-username "$admin_user" \
                --ssh-key-values "$ssh_key_path" \
                --public-ip-sku Standard \
                --output none &
            pids+=($!)
        done
        for pid in "${pids[@]}"; do
            wait "$pid"
        done
        echo "  Provisioned VMs ${batch_start} .. $(( batch_end - 1 )) / $(( rank_count - 1 ))"
    done
}

cleanup_azure_cluster() {
    local rg="$1"
    echo ""
    echo "[Cleanup] Triggering async deletion of Resource Group '${rg}'..."
    az group delete --name "$rg" --yes --no-wait --output none || true
    echo "Cleanup initiated. Zero ongoing Azure charges."
}