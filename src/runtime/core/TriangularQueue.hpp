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
// Architectural Layer: Lock-Free MPSC Worker Run Queue Declaration
// Purpose: Declares per-worker lock-free multi-producer inbox queues paired with non-blocking TrySteal work-stealing.

#ifndef TRIANGULAR_QUEUE_HPP
#define TRIANGULAR_QUEUE_HPP

#include "SchedulingDiscipline.hpp"

// Lock-free MPSC task inbox paired with TTAS priority storage and non-blocking TrySteal
class alignas(64) TriangularRunQueue
{
private:
    TaskContext*           InboxHead;                  // Pointer to user-space task control block and guarded stack
    volatile uint32_t      StorageBusy;                // TTAS spinlock serializing local dequeue and remote TrySteal
    PriorityQueueStorage   Storage;                    // O(1) 64-bit bitmap priority queue storage
    ISchedulingDiscipline* ActiveDiscipline;           // Pointer to active scheduling policy selecting tasks on this worker
    ISchedulingDiscipline* volatile PendingDiscipline; // Atomically staged replacement policy swapped in at next dequeue
    TriangularDiscipline DefaultDiscipline;            // Embedded default TriangularDiscipline policy instance

    void DrainInbox();

public:
    void Initialize(uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline);

    void SetDiscipline(ISchedulingDiscipline* NewDiscipline);

    void Enqueue(TaskContext* Task);

    TaskContext* DequeueNext(TaskContext* CurrentRunningTask);

    TaskContext* TrySteal();

    bool HasPendingWork() const;
};

#endif
