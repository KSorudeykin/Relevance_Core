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
// Architectural Layer: Multi-Node NUMA Cluster Orchestrator Interface
// Purpose: Declares process-wide NUMA discovery, cluster-wide policy/quantum updates, and cross-node task routing.

#ifndef NUMA_CLUSTER_HPP
#define NUMA_CLUSTER_HPP

#include "SchedulerEngine.hpp"

// Top-level multi-node NUMA orchestrator managing per-node SchedulerEngines
class NumaCluster
{
private:
    uint32_t        ActiveNodeCount;              // Number of populated physical NUMA nodes managed by the cluster
    SchedulerEngine Engines[OsAPI::MaxNumaNodes]; // Per-NUMA-node SchedulerEngine instances

public:
    void Initialize(uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline);

    bool StartAllNodes(uint32_t WorkersPerNode, uint32_t QuantumUs, uint32_t PollUs);

    void StopAllNodes();

    void SetClusterDiscipline(ISchedulingDiscipline* NewDiscipline);

    void SetClusterQuantumUs(uint32_t NewQuantumUs);

    void SubmitTaskToNode(TaskContext* Task);

    TaskContext* TryStealFromRemoteNodes(WorkerControl* ThiefWorker, uint8_t SourceNodeId);

    uint32_t GetActiveNodeCount() const;

    SchedulerEngine* GetNodeEngine(uint32_t NodeIndex);
};

#endif
