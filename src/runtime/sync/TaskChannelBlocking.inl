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
// Architectural Layer: TaskChannel Cooperative Blocking Send & Receive
// Purpose: Parks calling tasks cooperatively when full or empty and wakes peer waiters upon slot transitions.

#ifndef TASK_CHANNEL_BLOCKING_INL
#define TASK_CHANNEL_BLOCKING_INL

//---------------------------------
// Initializes Vyukov MPMC ring buffer slot sequences and FIFO wait queues
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::Initialize()
{
    this->Head          = 0;
    this->Tail          = 0;
    this->Closed        = 0;
    this->WaitQueueBusy = 0;
    this->SendWaitHead  = nullptr;
    this->SendWaitTail  = nullptr;
    this->RecvWaitHead  = nullptr;
    this->RecvWaitTail  = nullptr;

    for (uint32_t Index = 0; Index < Capacity; Index++) // Zero-based loop iteration index
    {
        this->Slots[Index].Sequence = static_cast<uint64_t>(Index);
    }
}

//---------------------------------
// Marks the channel closed and wakes all blocked senders and receivers
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::Close()
{
    WorkerControl* Worker = ChannelRuntimeBridge::GetCurrentWorker(); // Active OS worker thread control block resolved from TLS

    __atomic_store_n(&this->Closed, 1, __ATOMIC_SEQ_CST);

    this->WakeAllWaitersOnClose(Worker);
}

//---------------------------------
// Sends Value into the lock-free MPMC ring buffer, waking any receiver outside WaitQueueBusy
template <typename ItemType, uint32_t Capacity> bool TaskChannel<ItemType, Capacity>::Send(const ItemType& Value)
{
    while (true)
    {
        if (this->TrySend(Value))
        {
            return true;
        }

        if (__atomic_load_n(&this->Closed, __ATOMIC_ACQUIRE) != 0)
        {
            return false;
        }

        WorkerControl* Worker = ChannelRuntimeBridge::GetCurrentWorker(); // Active OS worker thread control block resolved from TLS

        if (Worker == nullptr || Worker->OwnerEngine == nullptr || Worker->CurrentTask == nullptr)
        {
            return false;
        }

        Worker->OwnerEngine->DisablePreemption();

        TaskContext* CurrentTask = Worker->CurrentTask; // Pointer to the currently executing TaskContext

        this->AcquireWaitQueue();

        TaskContext* ReceiverToWake = nullptr; // Blocked receiver popped after pushing a channel item

        uint32_t ReceiverEpoch = 0; // Captured park epoch of the popped receiver task

        if (this->TrySendCore(Value, true, &ReceiverToWake, &ReceiverEpoch))
        {
            this->ReleaseWaitQueue();

            if (ReceiverToWake != nullptr)
            {
                ChannelRuntimeBridge::WakeTaskForEpoch(Worker, ReceiverToWake, ReceiverEpoch);
            }

            Worker->OwnerEngine->EnablePreemption();

            return true;
        }

        if (__atomic_load_n(&this->Closed, __ATOMIC_ACQUIRE) != 0)
        {
            this->ReleaseWaitQueue();

            Worker->OwnerEngine->EnablePreemption();

            return false;
        }

        __atomic_store_n(&CurrentTask->WakeupTimeUs, 0ULL, __ATOMIC_RELEASE);
        __atomic_store_n(&CurrentTask->IsParking, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&CurrentTask->State, TaskState::Blocked, __ATOMIC_RELEASE);

        this->EnqueueSenderLocked(CurrentTask);

        this->ReleaseWaitQueue();

        ChannelRuntimeBridge::YieldCurrent(Worker);

        WorkerControl* ResumedWorker =
            ChannelRuntimeBridge::GetCurrentWorker(); // OS worker thread control block after context switch resume

        if (ResumedWorker != nullptr && ResumedWorker->OwnerEngine != nullptr)
        {
            ResumedWorker->OwnerEngine->EnablePreemption();
        }
    }
}

//---------------------------------
// Receives the next item from the lock-free MPMC ring buffer, waking any sender outside lock
template <typename ItemType, uint32_t Capacity> bool TaskChannel<ItemType, Capacity>::Receive(ItemType* OutValue)
{
    if (OutValue == nullptr)
    {
        return false;
    }

    while (true)
    {
        if (this->TryReceive(OutValue))
        {
            return true;
        }

        if (__atomic_load_n(&this->Closed, __ATOMIC_ACQUIRE) != 0)
        {
            return false;
        }

        WorkerControl* Worker = ChannelRuntimeBridge::GetCurrentWorker(); // Active OS worker thread control block resolved from TLS

        if (Worker == nullptr || Worker->OwnerEngine == nullptr || Worker->CurrentTask == nullptr)
        {
            return false;
        }

        Worker->OwnerEngine->DisablePreemption();

        TaskContext* CurrentTask = Worker->CurrentTask; // Pointer to the currently executing TaskContext

        this->AcquireWaitQueue();

        TaskContext* SenderToWake = nullptr; // Blocked sender popped after freeing a channel slot

        if (this->TryReceiveCore(OutValue, true, &SenderToWake))
        {
            this->ReleaseWaitQueue();

            if (SenderToWake != nullptr)
            {
                ChannelRuntimeBridge::WakeTask(Worker, SenderToWake);
            }

            Worker->OwnerEngine->EnablePreemption();

            return true;
        }

        if (__atomic_load_n(&this->Closed, __ATOMIC_ACQUIRE) != 0)
        {
            this->ReleaseWaitQueue();

            Worker->OwnerEngine->EnablePreemption();

            return false;
        }

        uint32_t CurrentEpoch = __atomic_add_fetch(&CurrentTask->ParkEpoch, 1U,
                                                   __ATOMIC_SEQ_CST); // Incremented per-task ParkEpoch preventing stale wakeup races

        __atomic_store_n(&CurrentTask->WakeupTimeUs, 0ULL, __ATOMIC_RELEASE);
        __atomic_store_n(&CurrentTask->IsParking, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&CurrentTask->State, TaskState::Blocked, __ATOMIC_RELEASE);

        ReceiverWaitNode WaitNode = {}; // Stack-allocated intrusive receiver waiter node

        WaitNode.DirectTask   = CurrentTask;
        WaitNode.Ticket       = nullptr;
        WaitNode.ChannelIndex = -1;
        WaitNode.ParkEpoch    = CurrentEpoch;
        WaitNode.Active       = 1;
        WaitNode.Next         = nullptr;

        this->EnqueueReceiverNodeLocked(&WaitNode);

        this->ReleaseWaitQueue();

        ChannelRuntimeBridge::YieldCurrent(Worker);

        this->AcquireWaitQueue();

        __atomic_store_n(&WaitNode.Active, 0U, __ATOMIC_RELEASE);

        this->ReleaseWaitQueue();

        WorkerControl* ResumedWorker =
            ChannelRuntimeBridge::GetCurrentWorker(); // OS worker thread control block after context switch resume

        if (ResumedWorker != nullptr && ResumedWorker->OwnerEngine != nullptr)
        {
            ResumedWorker->OwnerEngine->EnablePreemption();
        }
    }
}

#endif
