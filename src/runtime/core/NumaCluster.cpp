// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://apache.org
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

//---------------------------------
// Architectural Layer: Multi-Node NUMA Cluster Orchestrator Implementation
// Purpose: Initializes per-node SchedulerEngines across all discovered NUMA nodes and coordinates remote NUMA work-stealing.

#include "NumaCluster.hpp"

//---------------------------------
// Discovers populated NUMA nodes via OsAPI and initializes per-node scheduler engines
void NumaCluster::Initialize(uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline)
{
    uint8_t  NodeIds[OsAPI::MaxNumaNodes] = {}; // Array receiving populated physical NUMA node IDs from OsAPI
    uint32_t DiscoveredCount              = OsAPI::GetPopulatedNumaNodes(NodeIds, OsAPI::MaxNumaNodes); // Total count of Discovered items

    if (DiscoveredCount == 0)
    {
        NodeIds[0]      = 0;
        DiscoveredCount = 1;
    }

    this->ActiveNodeCount = DiscoveredCount;

    for (uint32_t SlotIndex = 0; SlotIndex < this->ActiveNodeCount; SlotIndex++) // Zero-based NUMA slot index initialized in Engines[]
    {
        this->Engines[SlotIndex].Initialize(NodeIds[SlotIndex], this, PriorityCount, InitialDiscipline);
    }
}


//---------------------------------
// Starts pinned worker threads and high-resolution watchdogs on every populated NUMA node
bool NumaCluster::StartAllNodes(uint32_t WorkersPerNode, uint32_t QuantumUs, uint32_t PollUs)
{
    for (uint32_t Index = 0; Index < this->ActiveNodeCount; Index++) // Zero-based loop iteration index
    {
        if (!this->Engines[Index].StartWorkers(WorkersPerNode, QuantumUs, PollUs))
        {
            return false;
        }
    }

    return true;
}


//---------------------------------
// Stops watchdogs and joins worker threads across all active NUMA nodes
void NumaCluster::StopAllNodes()
{
    for (uint32_t Index = 0; Index < this->ActiveNodeCount; Index++) // Zero-based loop iteration index
    {
        this->Engines[Index].StopWorkers();
    }
}


//---------------------------------
// Hot-swaps the scheduling discipline across every NUMA node in the cluster
void NumaCluster::SetClusterDiscipline(ISchedulingDiscipline* NewDiscipline)
{
    for (uint32_t Index = 0; Index < this->ActiveNodeCount; Index++) // Zero-based loop iteration index
    {
        this->Engines[Index].SetSchedulingDiscipline(NewDiscipline);
    }
}


//---------------------------------
// Updates the preemption quantum across all node watchdogs
void NumaCluster::SetClusterQuantumUs(uint32_t NewQuantumUs)
{
    for (uint32_t Index = 0; Index < this->ActiveNodeCount; Index++) // Zero-based loop iteration index
    {
        this->Engines[Index].SetWatchdogQuantumUs(NewQuantumUs);
    }
}


//---------------------------------
// Submits Task to its preferred NUMA node (clamped to ActiveNodeCount)
void NumaCluster::SubmitTaskToNode(TaskContext* Task)
{
    if (Task == nullptr || this->ActiveNodeCount == 0)
    {
        return;
    }

    uint32_t TargetSlot =
        static_cast<uint32_t>(Task->PreferredNumaNode) % this->ActiveNodeCount; // Target NUMA engine slot computed modulo ActiveNodeCount

    this->Engines[TargetSlot].SubmitTask(Task);
}


//---------------------------------
// Attempts cross-NUMA work-stealing from peer nodes when local node queues are empty
TaskContext* NumaCluster::TryStealFromRemoteNodes(WorkerControl* ThiefWorker, uint8_t SourceNodeId)
{
    if (ThiefWorker == nullptr || this->ActiveNodeCount <= 1)
    {
        return nullptr;
    }

    for (uint32_t Index = 0; Index < this->ActiveNodeCount; Index++) // Zero-based loop iteration index
    {
        if (this->Engines[Index].GetNodeId() != SourceNodeId)
        {
            TaskContext* Stolen =
                this->Engines[Index].TryStealFromLocalWorkers(ThiefWorker); // Runnable TaskContext acquired via lock-free work-stealing

            if (Stolen != nullptr)
            {
                return Stolen;
            }
        }
    }

    return nullptr;
}


//---------------------------------
// Returns number of populated NUMA nodes active in this cluster
uint32_t NumaCluster::GetActiveNodeCount() const
{
    return this->ActiveNodeCount;
}


//---------------------------------
// Returns pointer to the SchedulerEngine managing NodeIndex
SchedulerEngine* NumaCluster::GetNodeEngine(uint32_t NodeIndex)
{
    if (NodeIndex >= this->ActiveNodeCount)
    {
        return nullptr;
    }

    return &this->Engines[NodeIndex];
}
