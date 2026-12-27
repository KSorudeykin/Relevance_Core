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
// Architectural Layer: Lock-Free MPSC Run Queue & Work-Stealing Implementation
// Purpose: Implements atomic CAS inbox pushes, FIFO batch draining, live discipline hot-swaps, and non-blocking victim queue stealing.

#include "TriangularQueue.hpp"

//---------------------------------
// Initializes lock-free inbox, storage, and initial scheduling discipline
void TriangularRunQueue::Initialize(uint32_t PriorityCount, ISchedulingDiscipline* InitialDiscipline)
{
    this->InboxHead         = nullptr;
    this->StorageBusy       = 0;
    this->PendingDiscipline = nullptr;

    this->Storage.Reset(PriorityCount);

    this->ActiveDiscipline = (InitialDiscipline != nullptr) ? InitialDiscipline : &this->DefaultDiscipline;

    this->ActiveDiscipline->OnActivate(&this->Storage);
}


//---------------------------------
// Schedules a lock-free discipline hot-swap applied on the owning worker's next dequeue
void TriangularRunQueue::SetDiscipline(ISchedulingDiscipline* NewDiscipline)
{
    if (NewDiscipline != nullptr)
    {
        __atomic_store_n(&this->PendingDiscipline, NewDiscipline, __ATOMIC_RELEASE);
    }
}


//---------------------------------
// Lock-free multi-producer push onto InboxHead via atomic compare-exchange (no spinlocks)
void TriangularRunQueue::Enqueue(TaskContext* Task)
{
    if (Task == nullptr)
    {
        return;
    }

    __atomic_store_n(&Task->State, TaskState::Ready, __ATOMIC_RELEASE);

    TaskContext* ExpectedHead =
        __atomic_load_n(&this->InboxHead, __ATOMIC_RELAXED); // Expected atomic list head pointer for lock-free CAS push

    do
    {
        __atomic_store_n(&Task->Next, ExpectedHead, __ATOMIC_RELAXED);
    } while (!__atomic_compare_exchange_n(&this->InboxHead, &ExpectedHead, Task, true, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
}


//---------------------------------
// Atomically detaches the lock-free InboxHead stack and inserts tasks in FIFO order
void TriangularRunQueue::DrainInbox()
{
    TaskContext* Batch =
        __atomic_exchange_n(&this->InboxHead, nullptr, __ATOMIC_ACQ_REL); // Detached lock-free MPSC inbox task list drained in FIFO order

    if (Batch == nullptr)
    {
        return;
    }

    TaskContext* Reversed = nullptr; // FIFO-ordered task list reversed from MPSC inbox

    while (Batch != nullptr)
    {
        TaskContext* NextNode = Batch->Next; // Next intrusive task or waiter node in linked list

        Batch->Next = Reversed;
        Reversed    = Batch;
        Batch       = NextNode;
    }

    while (Reversed != nullptr)
    {
        TaskContext* NextNode = Reversed->Next; // Next intrusive task or waiter node in linked list

        Reversed->Next = nullptr;
        this->ActiveDiscipline->OnEnqueue(&this->Storage, Reversed);
        Reversed = NextNode;
    }
}


//---------------------------------
// Selects next task on the owning worker using cache-friendly TTAS serialization
TaskContext* TriangularRunQueue::DequeueNext(TaskContext* CurrentRunningTask)
{
    while (__atomic_load_n(&this->StorageBusy, __ATOMIC_RELAXED) != 0 || __atomic_exchange_n(&this->StorageBusy, 1U, __ATOMIC_ACQ_REL) != 0)
    {
        __asm__ __volatile__("pause" ::: "memory");
    }

    ISchedulingDiscipline* Swap = __atomic_exchange_n(&this->PendingDiscipline, nullptr,
                                                      __ATOMIC_ACQ_REL); // Atomically staged replacement ISchedulingDiscipline pointer

    if (Swap != nullptr)
    {
        this->ActiveDiscipline = Swap;
        this->ActiveDiscipline->OnActivate(&this->Storage);
    }

    this->DrainInbox();

    TaskContext* Chosen = (this->ActiveDiscipline != nullptr) // Highest-eligibility task selected by scheduling discipline
                              ? this->ActiveDiscipline->SelectNext(&this->Storage, CurrentRunningTask)
                              : nullptr; // Returns nullptr when no runnable task exists in local queue

    __atomic_store_n(&this->StorageBusy, 0U, __ATOMIC_RELEASE);

    return Chosen;
}


//---------------------------------
// Single-instruction non-blocking work-stealing attempt (never spins if victim is busy)
TaskContext* TriangularRunQueue::TrySteal()
{
    if (__atomic_load_n(&this->StorageBusy, __ATOMIC_RELAXED) != 0)
    {
        return nullptr;
    }

    if (__atomic_exchange_n(&this->StorageBusy, 1U, __ATOMIC_ACQ_REL) != 0)
    {
        return nullptr;
    }

    this->DrainInbox();

    TaskContext* Stolen = (this->ActiveDiscipline != nullptr) // Runnable task acquired via lock-free work-stealing
                              ? this->ActiveDiscipline->SelectNext(&this->Storage, nullptr)
                              : nullptr; // Returns nullptr when victim queue is locked or has no stealable task

    __atomic_store_n(&this->StorageBusy, 0U, __ATOMIC_RELEASE);

    return Stolen;
}


//---------------------------------
// Lock-free check indicating whether tasks exist in either the inbox or priority storage
bool TriangularRunQueue::HasPendingWork() const
{
    return (__atomic_load_n(&this->InboxHead, __ATOMIC_ACQUIRE) != nullptr) ||
           (__atomic_load_n(&this->Storage.ReadyBitmap, __ATOMIC_ACQUIRE) != 0);
}
