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
// Architectural Layer: Per-NUMA-Node Worker Pool & Task Submission Engine
// Purpose: Manages worker thread lifecycles, sub-microsecond futex idle parking, round-robin task submission, and local work-stealing.

#include "SchedulerEngine.hpp"
#include "NumaCluster.hpp"

//---------------------------------
// OS worker thread entry point registering TLS/guard handlers and entering idle loop
uint32_t SchedulerEngine::WorkerThreadEntry(void* Parameter)
{
    WorkerControl* Worker = static_cast<WorkerControl*>(Parameter); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->OwnerEngine == nullptr)
    {
        return 1;
    }

    SchedulerEngine::RegisterWorkerTlsAndGuards(Worker);

    Worker->OwnerEngine->RunWorkerIdleLoop(Worker);

    return 0;
}


//---------------------------------
// Idle loop using sub-microsecond FutexWait32 (WaitOnAddress / SYS_futex)
void SchedulerEngine::RunWorkerIdleLoop(WorkerControl* Worker)
{
    while (__atomic_load_n(&this->ShutdownRequested, __ATOMIC_ACQUIRE) == 0)
    {
        uint32_t ObservedSignal =
            __atomic_load_n(&Worker->WakeSignal, __ATOMIC_ACQUIRE); // Atomic WakeSignal value sampled prior to FutexWait32

        __atomic_store_n(&Worker->IsIdle, 1, __ATOMIC_SEQ_CST);

        this->YieldCurrentTask();

        if (__atomic_load_n(&this->ShutdownRequested, __ATOMIC_ACQUIRE) != 0)
        {
            break;
        }

        if (__atomic_load_n(&Worker->IsIdle, __ATOMIC_ACQUIRE) != 0 &&
            (Worker->LocalQueue == nullptr || !Worker->LocalQueue->HasPendingWork()))
        {
            OsAPI::FutexWait32(&Worker->WakeSignal, ObservedSignal, 2U);
        }
    }
}


//---------------------------------
// Initializes per-worker run queues on this NUMA node
void SchedulerEngine::Initialize
(
    uint8_t AssignedNodeId,                  // Physical NUMA node ID assigned to this engine
    NumaCluster* Cluster,                    // Back-pointer to parent NumaCluster orchestrator
    uint32_t PriorityCount,                  // Number of active priority buckets (1..16)
    ISchedulingDiscipline* InitialDiscipline // Initial scheduling policy activated on worker queues
)
{
    this->NodeId            = AssignedNodeId;
    this->ParentCluster     = Cluster;
    this->PriorityLevels    = PriorityCount;
    this->WorkerCount       = 0;
    this->ShutdownRequested = 0;
    this->SubmitCursor      = 0;

    for (uint32_t Index = 0; Index < OsAPI::MaxWorkersPerNode; Index++) // Zero-based loop iteration index
    {
        this->WorkerQueues[Index].Initialize(PriorityCount, InitialDiscipline);
    }
}


//---------------------------------
// Spawns pinned OS worker threads and starts the node's high-resolution watchdog
bool SchedulerEngine::StartWorkers(uint32_t ThreadCount, uint32_t QuantumUs, uint32_t PollUs)
{
    if (ThreadCount == 0)
    {
        ThreadCount = 1;
    }

    if (ThreadCount > OsAPI::MaxWorkersPerNode)
    {
        ThreadCount = OsAPI::MaxWorkersPerNode;
    }

    this->WorkerCount       = ThreadCount;
    this->ShutdownRequested = 0;

    for (uint32_t Index = 0; Index < this->WorkerCount; Index++) // Zero-based loop iteration index
    {
        this->Workers[Index].Initialize(Index, this->NodeId, this, &this->WorkerQueues[Index]);
    }

    for (uint32_t Index = 0; Index < this->WorkerCount; Index++) // Zero-based loop iteration index
    {
        this->Workers[Index].ThreadHandle =
            OsAPI::SpawnPinnedWorkerThread(&SchedulerEngine::WorkerThreadEntry, &this->Workers[Index], this->NodeId, Index);

        if (this->Workers[Index].ThreadHandle == nullptr)
        {
            return false;
        }
    }

    return this->TimerWatchdog.Start(this, this->Workers, this->WorkerCount, QuantumUs, PollUs);
}


//---------------------------------
// Stops the watchdog, wakes all futex sleepers, and joins worker threads
void SchedulerEngine::StopWorkers()
{
    __atomic_store_n(&this->ShutdownRequested, 1, __ATOMIC_RELEASE);

    this->TimerWatchdog.Stop();

    for (uint32_t Index = 0; Index < this->WorkerCount; Index++) // Zero-based loop iteration index
    {
        __atomic_add_fetch(&this->Workers[Index].WakeSignal, 1U, __ATOMIC_SEQ_CST);

        OsAPI::FutexWakeAll32(&this->Workers[Index].WakeSignal);
    }

    for (uint32_t Index = 0; Index < this->WorkerCount; Index++) // Zero-based loop iteration index
    {
        if (this->Workers[Index].ThreadHandle != nullptr)
        {
            OsAPI::JoinAndCloseThread(this->Workers[Index].ThreadHandle);
            this->Workers[Index].ThreadHandle = nullptr;
        }
    }
}


//---------------------------------
// Updates the active scheduling discipline across all worker queues on this node
void SchedulerEngine::SetSchedulingDiscipline(ISchedulingDiscipline* NewDiscipline)
{
    for (uint32_t Index = 0; Index < OsAPI::MaxWorkersPerNode; Index++) // Zero-based loop iteration index
    {
        this->WorkerQueues[Index].SetDiscipline(NewDiscipline);
    }
}


//---------------------------------
// Updates the preemption time-slice quantum on this node's watchdog
void SchedulerEngine::SetWatchdogQuantumUs(uint32_t NewQuantumUs)
{
    this->TimerWatchdog.SetQuantumUs(NewQuantumUs);
}


//---------------------------------
// Lock-free task submission with sub-microsecond futex worker wakeup
void SchedulerEngine::SubmitTask(TaskContext* Task)
{
    if (Task == nullptr || this->WorkerCount == 0)
    {
        return;
    }

    __atomic_store_n(&Task->LastEngine, this, __ATOMIC_RELEASE);
    __atomic_store_n(&Task->State, TaskState::Running, __ATOMIC_RELEASE);

    uint32_t Ticket = __atomic_fetch_add(&this->SubmitCursor, 1U,
                                         __ATOMIC_RELAXED); // Monotonic round-robin submission counter distributing tasks across workers

    uint32_t TargetIdx = Ticket % this->WorkerCount; // Round-robin worker index on this node selected to receive Task

    this->WorkerQueues[TargetIdx].Enqueue(Task);
    this->Workers[TargetIdx].SignalWake();
}


//---------------------------------
// Attempts lock-free work-stealing from peer workers on this same NUMA node
TaskContext* SchedulerEngine::TryStealFromLocalWorkers(WorkerControl* ThiefWorker)
{
    if (ThiefWorker == nullptr || this->WorkerCount <= 1)
    {
        return nullptr;
    }

    uint32_t StartIndex =
        (ThiefWorker->WorkerIndex + 1U) % this->WorkerCount; // Neighbor worker index where local work-stealing scan begins

    for (uint32_t Offset = 0; Offset < (this->WorkerCount - 1U); Offset++) // Circular peer offset scanned across local workers on this node
    {
        uint32_t VictimIdx = (StartIndex + Offset) % this->WorkerCount; // Candidate peer worker index inspected for stealable tasks

        TaskContext* Stolen = this->WorkerQueues[VictimIdx].TrySteal(); // Runnable TaskContext acquired via lock-free work-stealing

        if (Stolen != nullptr)
        {
            __atomic_store_n(&Stolen->LastEngine, this, __ATOMIC_RELEASE);

            return Stolen;
        }
    }

    return nullptr;
}
