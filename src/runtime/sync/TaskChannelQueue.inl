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
// Architectural Layer: TaskChannel FIFO Waiter Queue Internals
// Purpose: Manages internal sender/receiver wait lists and broadcast close wakeups outside spinlocks.

#ifndef TASK_CHANNEL_QUEUE_INL
#define TASK_CHANNEL_QUEUE_INL

//---------------------------------
// Acquires internal wait-list serialization guard (never held across ring buffer ops or WakeTask)
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::AcquireWaitQueue()
{
    while (__atomic_load_n(&this->WaitQueueBusy, __ATOMIC_RELAXED) != 0 || __atomic_test_and_set(&this->WaitQueueBusy, __ATOMIC_ACQUIRE))
    {
        __asm__ __volatile__("pause" ::: "memory");
    }
}

//---------------------------------
// Releases internal wait-list serialization guard
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::ReleaseWaitQueue()
{
    __atomic_clear(&this->WaitQueueBusy, __ATOMIC_RELEASE);
}

//---------------------------------
// Appends a blocked sender to the FIFO sender queue (caller holds WaitQueueBusy)
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::EnqueueSenderLocked(TaskContext* Sender)
{
    Sender->Next = nullptr;

    if (this->SendWaitTail != nullptr)
    {
        this->SendWaitTail->Next = Sender;
        this->SendWaitTail       = Sender;
    }
    else
    {
        this->SendWaitHead = Sender;
        this->SendWaitTail = Sender;
    }
}

//---------------------------------
// Pops the oldest blocked sender in FIFO order so caller can wake it outside WaitQueueBusy
template <typename ItemType, uint32_t Capacity> TaskContext* TaskChannel<ItemType, Capacity>::PopBlockedSender(bool AlreadyLocked)
{
    if (!AlreadyLocked && __atomic_load_n(&this->SendWaitHead, __ATOMIC_ACQUIRE) == nullptr)
    {
        return nullptr;
    }

    if (!AlreadyLocked)
    {
        this->AcquireWaitQueue();
    }

    TaskContext* Chosen = this->SendWaitHead; // TaskContext selected from the priority queue

    if (Chosen != nullptr)
    {
        this->SendWaitHead = Chosen->Next;

        if (this->SendWaitHead == nullptr)
        {
            this->SendWaitTail = nullptr;
        }

        Chosen->Next = nullptr;
    }

    if (!AlreadyLocked)
    {
        this->ReleaseWaitQueue();
    }

    return Chosen;
}

//---------------------------------
// Appends a receiver or ChannelSelect wait node to the FIFO receiver queue (caller holds guard)
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::EnqueueReceiverNodeLocked(ReceiverWaitNode* Node)
{
    Node->Next = nullptr;

    if (this->RecvWaitTail != nullptr)
    {
        this->RecvWaitTail->Next = Node;
        this->RecvWaitTail       = Node;
    }
    else
    {
        this->RecvWaitHead = Node;
        this->RecvWaitTail = Node;
    }
}

//---------------------------------
// Pops the oldest active receiver/Select waiter so caller can wake it outside WaitQueueBusy
template <typename ItemType, uint32_t Capacity>
TaskContext* TaskChannel<ItemType, Capacity>::PopReadyReceiver(bool AlreadyLocked, uint32_t* OutEpoch)
{
    if (!AlreadyLocked && __atomic_load_n(&this->RecvWaitHead, __ATOMIC_ACQUIRE) == nullptr)
    {
        return nullptr;
    }

    if (!AlreadyLocked)
    {
        this->AcquireWaitQueue();
    }

    TaskContext* TaskToWake = nullptr; // Target blocked task selected for wakeup

    uint32_t TargetEpoch = 0; // Captured park epoch associated with the waking waiter

    while (this->RecvWaitHead != nullptr)
    {
        ReceiverWaitNode* Node = this->RecvWaitHead; // Head waiter node inspected while scanning for an unclaimed receiver

        this->RecvWaitHead = Node->Next;

        if (this->RecvWaitHead == nullptr)
        {
            this->RecvWaitTail = nullptr;
        }

        Node->Next = nullptr;

        if (__atomic_exchange_n(&Node->Active, 0U, __ATOMIC_ACQ_REL) == 0)
        {
            continue;
        }

        if (Node->Ticket != nullptr)
        {
            uint32_t Expected = 0; // Expected atomic value for compare-exchange

            if (__atomic_compare_exchange_n(&Node->Ticket->Claimed, &Expected, 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            {
                __atomic_store_n(&Node->Ticket->WinningChannelIndex, Node->ChannelIndex, __ATOMIC_RELEASE);
                TaskToWake  = Node->Ticket->WaitingTask;
                TargetEpoch = Node->Ticket->ParkEpoch;
                break;
            }
        }

        else if (Node->DirectTask != nullptr)
        {
            TaskToWake  = Node->DirectTask;
            TargetEpoch = Node->ParkEpoch;
            break;
        }
    }

    if (!AlreadyLocked)
    {
        this->ReleaseWaitQueue();
    }

    if (OutEpoch != nullptr)
    {
        *OutEpoch = TargetEpoch; // Captured park epoch written to caller output pointer
    }

    return TaskToWake;
}

//---------------------------------
// Drains and wakes every blocked sender and receiver when the channel closes
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::WakeAllWaitersOnClose(WorkerControl* CallerWorker)
{
    this->AcquireWaitQueue();

    TaskContext* Senders = this->SendWaitHead; // Pointer to user-space task control block and guarded stack

    this->SendWaitHead = nullptr;
    this->SendWaitTail = nullptr;

    ReceiverWaitNode* Receivers = this->RecvWaitHead; // Detached FIFO list of all receivers woken during Close()

    this->RecvWaitHead = nullptr;
    this->RecvWaitTail = nullptr;

    this->ReleaseWaitQueue();

    while (Senders != nullptr)
    {
        TaskContext* NextSender = Senders->Next; // Next blocked sender task in FIFO wait queue

        Senders->Next = nullptr;
        ChannelRuntimeBridge::WakeTask(CallerWorker, Senders);
        Senders = NextSender;
    }

    while (Receivers != nullptr)
    {
        ReceiverWaitNode* Node = Receivers; // Current receiver waiter node iterated during Close() broadcast

        Receivers  = Receivers->Next;
        Node->Next = nullptr;

        if (__atomic_exchange_n(&Node->Active, 0U, __ATOMIC_ACQ_REL) == 0)
        {
            continue;
        }

        if (Node->Ticket != nullptr)
        {
            uint32_t Expected = 0; // Expected atomic value for compare-exchange

            if (__atomic_compare_exchange_n(&Node->Ticket->Claimed, &Expected, 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            {
                __atomic_store_n(&Node->Ticket->WinningChannelIndex, Node->ChannelIndex, __ATOMIC_RELEASE);

                ChannelRuntimeBridge::WakeTaskForEpoch(CallerWorker, Node->Ticket->WaitingTask, Node->Ticket->ParkEpoch);
            }
        }

        else if (Node->DirectTask != nullptr)
        {
            ChannelRuntimeBridge::WakeTaskForEpoch(CallerWorker, Node->DirectTask, Node->ParkEpoch);
        }
    }
}

#endif
