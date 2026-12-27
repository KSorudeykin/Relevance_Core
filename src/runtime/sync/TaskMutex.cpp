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
// Architectural Layer: Cooperative Atomic CAS Mutex Implementation
// Purpose: Fast-paths uncontended locks via atomic CAS and cooperatively parks contended tasks on a FIFO waiter queue.

#include "TaskSync.hpp"
#include "SchedulerEngine.hpp"

//---------------------------------
// Initializes lock-free fast-path mutex state and empty FIFO waiter queue
void TaskMutex::Initialize()
{
    this->State     = 0;
    this->QueueBusy = 0;
    this->OwnerTask = nullptr;
    this->WaitHead  = nullptr;
    this->WaitTail  = nullptr;
}


//---------------------------------
// Acquires internal queue serialization guard (never held across WakeTask or Yield)
void TaskMutex::AcquireQueue()
{
    while (__atomic_load_n(&this->QueueBusy, __ATOMIC_RELAXED) != 0 || __atomic_test_and_set(&this->QueueBusy, __ATOMIC_ACQUIRE))
    {
        __asm__ __volatile__("pause" ::: "memory");
    }
}


//---------------------------------
// Releases internal queue serialization guard
void TaskMutex::ReleaseQueue()
{
    __atomic_clear(&this->QueueBusy, __ATOMIC_RELEASE);
}


//---------------------------------
// Lock-free CAS fast path; parks calling task into FIFO queue under QueueBusy on contention
void TaskMutex::Lock()
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->OwnerEngine == nullptr || Worker->CurrentTask == nullptr)
    {
        return;
    }

    TaskContext* Current = Worker->CurrentTask; // Pointer to the currently executing TaskContext

    // Fast path: uncontended lock acquisition
    uint32_t Expected = 0; // Expected atomic value for compare-exchange

    if (__atomic_compare_exchange_n(&this->State, &Expected, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
        __atomic_store_n(&this->OwnerTask, Current, __ATOMIC_RELEASE);

        return;
    }

    Worker->OwnerEngine->DisablePreemption();

    this->AcquireQueue();

    // Re-check under QueueBusy so we can never race with Unlock()
    Expected = 0;

    if (__atomic_compare_exchange_n(&this->State, &Expected, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
        __atomic_store_n(&this->OwnerTask, Current, __ATOMIC_RELEASE);

        this->ReleaseQueue();

        Worker->OwnerEngine->EnablePreemption();

        return;
    }

    __atomic_store_n(&Current->Next, nullptr, __ATOMIC_RELEASE);
    __atomic_store_n(&Current->WakeupTimeUs, 0ULL, __ATOMIC_RELEASE);
    __atomic_store_n(&Current->IsParking, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&Current->State, TaskState::Blocked, __ATOMIC_RELEASE);

    if (this->WaitTail != nullptr)
    {
        this->WaitTail->Next = Current;
        this->WaitTail       = Current;
    }
    else
    {
        this->WaitHead = Current;
        this->WaitTail = Current;
    }

    this->ReleaseQueue();

    Worker->OwnerEngine->YieldCurrentTask();

    WorkerControl* ResumedWorker = SchedulerEngine::GetCurrentWorkerFromTls(); // OS worker thread control block after context switch resume

    if (ResumedWorker != nullptr && ResumedWorker->OwnerEngine != nullptr)
    {
        ResumedWorker->OwnerEngine->EnablePreemption();
    }
}


//---------------------------------
// Releases lock or transfers ownership directly to next FIFO waiter with zero lost wakeups
void TaskMutex::Unlock()
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker != nullptr && Worker->OwnerEngine != nullptr)
    {
        Worker->OwnerEngine->DisablePreemption();
    }

    this->AcquireQueue();

    TaskContext* NextWaiter = this->WaitHead; // Next task waiting to acquire TaskMutex ownership

    if (NextWaiter != nullptr)
    {
        this->WaitHead = NextWaiter->Next;

        if (this->WaitHead == nullptr)
        {
            this->WaitTail = nullptr;
        }

        NextWaiter->Next = nullptr;

        // Transfer ownership directly to NextWaiter (State remains 1U)
        __atomic_store_n(&this->OwnerTask, NextWaiter, __ATOMIC_RELEASE);

        this->ReleaseQueue();

        if (Worker != nullptr && Worker->OwnerEngine != nullptr)
        {
            Worker->OwnerEngine->EnablePreemption();
        }

        ChannelRuntimeBridge::WakeTask(Worker, NextWaiter);

        return;
    }

    __atomic_store_n(&this->OwnerTask, nullptr, __ATOMIC_RELEASE);
    __atomic_store_n(&this->State, 0U, __ATOMIC_RELEASE);

    this->ReleaseQueue();

    if (Worker != nullptr && Worker->OwnerEngine != nullptr)
    {
        Worker->OwnerEngine->EnablePreemption();
    }
}
