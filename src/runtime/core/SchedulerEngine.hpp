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
// Architectural Layer: Per-NUMA-Node Cooperative-Preemptive Scheduler Interface
// Purpose: Declares inline Safepoint() polling, preemption guards, cooperative TaskSleepUs, and context-switching methods.

#ifndef SCHEDULER_ENGINE_HPP
#define SCHEDULER_ENGINE_HPP

#include "TriangularQueue.hpp"
#include "WatchdogWin64.hpp"

class NumaCluster; // Forward-declared multi-node NUMA cluster orchestrator

// Per-NUMA-node worker thread pool, futex idle loop, watchdog, and work-stealer
class SchedulerEngine
{
private:
    uint32_t           PriorityLevels;                    // Number of priority buckets configured on this scheduler engine
    uint32_t           WorkerCount;                       // Number of pinned OS worker threads active on this NUMA node
    uint8_t            NodeId;                            // Assigned physical NUMA node identifier
    NumaCluster*       ParentCluster;                     // Back-pointer to the owning NumaCluster for remote work-stealing
    volatile uint32_t  ShutdownRequested;                 // Atomic flag signaling worker threads to exit RunWorkerIdleLoop
    volatile uint32_t  SubmitCursor;                      // Atomic round-robin counter distributing submitted tasks across local workers
    WorkerControl      Workers[OsAPI::MaxWorkersPerNode]; // Per-worker control blocks on this NUMA node
    TriangularRunQueue WorkerQueues[OsAPI::MaxWorkersPerNode]; // Per-worker lock-free run queues on this NUMA node
    Watchdog           TimerWatchdog;                          // High-resolution watchdog timer waking sleepers and flagging expired quanta

    static uint32_t WorkerThreadEntry(void* Parameter);

    static void RegisterWorkerTlsAndGuards(WorkerControl* Worker);

    void RunWorkerIdleLoop(WorkerControl* Worker);

public:
    static WorkerControl* GetCurrentWorkerFromTls();

    //---------------------------------
    // Zero-overhead inline cooperative safepoint (~0.5 ns) for tight loops & hot paths
    __attribute__((always_inline, no_instrument_function)) static inline void Safepoint()
    {
        WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

        if (__builtin_expect(Worker != nullptr && __atomic_load_n(&Worker->PreemptRequested, __ATOMIC_RELAXED) != 0, 0))
        {
            if (Worker->OwnerEngine != nullptr)
            {
                Worker->OwnerEngine->PollPreemption(Worker);
            }
        }
    }

    void Initialize(uint8_t AssignedNodeId, NumaCluster* Cluster, uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline);

    bool StartWorkers(uint32_t ThreadCount, uint32_t QuantumUs, uint32_t PollUs);

    void StopWorkers();

    void SetSchedulingDiscipline(ISchedulingDiscipline* NewDiscipline);

    void SetWatchdogQuantumUs(uint32_t NewQuantumUs);

    void SubmitTask(TaskContext* Task);

    TaskContext* TryStealFromLocalWorkers(WorkerControl* ThiefWorker);

    void PollPreemption(WorkerControl* Worker);

    void DisablePreemption();

    void EnablePreemption();

    void RequestWorkerPreempt(WorkerControl* Target);

    void TaskSleepUs(uint64_t Microseconds);

    void FinishContextSwitch(WorkerControl* Worker);

    void YieldCurrentTask();

    uint32_t GetWorkerCount() const;

    uint8_t GetNodeId() const;

    uint64_t GetWorkerQuantumId(uint32_t WorkerIdx) const;

    uint64_t GetWorkerCooperativePreempts(uint32_t WorkerIdx) const;

    uint64_t GetWorkerDeferredPreempts(uint32_t WorkerIdx) const;

    void GetWorkerNanosecondMetrics
    (
        uint32_t WorkerIdx,       // Zero-based worker thread index on this NUMA node
        uint64_t* OutAvgSwitchNs, // Output average context-switch latency in nanoseconds
        uint64_t* OutMinSwitchNs, // Output minimum context-switch latency in nanoseconds
        uint64_t* OutMaxSwitchNs, // Output maximum context-switch latency in nanoseconds
        uint64_t* OutAvgStealNs   // Output average work-stealing latency in nanoseconds
    ) const;
};

#endif
