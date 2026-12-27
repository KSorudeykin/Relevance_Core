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
// Architectural Layer: TaskChannel Lock-Free Ring Core & Select Registration
// Purpose: Implements atomic Vyukov sequence-numbered slot transfers and atomic ChannelSelect waiter registration.

#ifndef TASK_CHANNEL_SELECT_INL
#define TASK_CHANNEL_SELECT_INL

//---------------------------------
// Core Vyukov MPMC ring buffer send returning popped receiver so wakeup runs lock-free
template <typename ItemType, uint32_t Capacity> bool TaskChannel<ItemType, Capacity>::TrySendCore
(
    const ItemType& Value,           // Typed item payload copied into the ring buffer slot
    bool AlreadyLocked,              // True if caller already holds WaitQueueBusy spinlock
    TaskContext** OutReceiverToWake, // Output pointer receiving popped blocked receiver task
    uint32_t* OutReceiverEpoch       // Output park epoch captured from popped receiver
)
{
    if (OutReceiverToWake != nullptr)
    {
        *OutReceiverToWake = nullptr; // Popped blocked receiver TaskContext returned to caller
    }

    if (__atomic_load_n(&this->Closed, __ATOMIC_ACQUIRE) != 0)
    {
        return false;
    }

    ChannelSlot* Slot = nullptr; // Target Vyukov ring buffer slot pointer

    uint64_t Pos = __atomic_load_n(&this->Tail, __ATOMIC_RELAXED); // Monotonic 64-bit ring-buffer slot sequence position

    while (true)
    {
        if (__atomic_load_n(&this->Closed, __ATOMIC_ACQUIRE) != 0)
        {
            return false;
        }

        Slot = &this->Slots[Pos & (Capacity - 1U)];

        uint64_t Seq = __atomic_load_n(&Slot->Sequence, __ATOMIC_ACQUIRE); // Per-slot Vyukov atomic sequence stamp

        int64_t Dif =
            static_cast<int64_t>(Seq) - static_cast<int64_t>(Pos); // Signed difference between slot sequence stamp and cursor position

        if (Dif == 0)
        {
            if (__atomic_compare_exchange_n(&this->Tail, &Pos, Pos + 1ULL, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            {
                break;
            }
        }

        else if (Dif < 0)
        {
            return false;
        }
        else
        {
            Pos = __atomic_load_n(&this->Tail, __ATOMIC_RELAXED);
        }
    }

    Slot->Data = Value;
    __atomic_store_n(&Slot->Sequence, Pos + 1ULL, __ATOMIC_RELEASE);

    TaskContext* Receiver = this->PopReadyReceiver(AlreadyLocked, OutReceiverEpoch); // Popped receiver TaskContext woken after channel send

    if (OutReceiverToWake != nullptr)
    {
        *OutReceiverToWake = Receiver; // Popped blocked receiver TaskContext returned to caller
    }

    return true;
}

//---------------------------------
// Core Vyukov MPMC ring buffer receive returning popped sender so wakeup runs lock-free
template <typename ItemType, uint32_t Capacity>
bool TaskChannel<ItemType, Capacity>::TryReceiveCore(ItemType* OutValue, bool AlreadyLocked, TaskContext** OutSenderToWake)
{
    if (OutSenderToWake != nullptr)
    {
        *OutSenderToWake = nullptr; // Popped blocked sender TaskContext returned to caller
    }

    if (OutValue == nullptr)
    {
        return false;
    }

    ChannelSlot* Slot = nullptr; // Target Vyukov ring buffer slot pointer

    uint64_t Pos = __atomic_load_n(&this->Head, __ATOMIC_RELAXED); // Monotonic 64-bit ring-buffer slot sequence position

    while (true)
    {
        Slot = &this->Slots[Pos & (Capacity - 1U)];

        uint64_t Seq = __atomic_load_n(&Slot->Sequence, __ATOMIC_ACQUIRE); // Per-slot Vyukov atomic sequence stamp

        int64_t Dif = static_cast<int64_t>(Seq) -
                      static_cast<int64_t>(Pos + 1ULL); // Signed difference between slot sequence stamp and cursor position

        if (Dif == 0)
        {
            if (__atomic_compare_exchange_n(&this->Head, &Pos, Pos + 1ULL, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            {
                break;
            }
        }

        else if (Dif < 0)
        {
            return false;
        }
        else
        {
            Pos = __atomic_load_n(&this->Head, __ATOMIC_RELAXED);
        }
    }

    *OutValue = Slot->Data; // Dequeued item payload copied into caller output pointer

    __atomic_store_n(&Slot->Sequence, Pos + static_cast<uint64_t>(Capacity), __ATOMIC_RELEASE);

    TaskContext* Sender = this->PopBlockedSender(AlreadyLocked); // Popped sender TaskContext woken after channel receive

    if (OutSenderToWake != nullptr)
    {
        *OutSenderToWake = Sender; // Popped blocked sender TaskContext returned to caller
    }

    return true;
}

//---------------------------------
// Public lock-free non-blocking MPMC ring buffer send
template <typename ItemType, uint32_t Capacity> bool TaskChannel<ItemType, Capacity>::TrySend(const ItemType& Value)
{
    TaskContext* ReceiverToWake = nullptr; // Blocked receiver popped after pushing a channel item

    uint32_t ReceiverEpoch = 0; // Captured park epoch of the popped receiver task

    if (!this->TrySendCore(Value, false, &ReceiverToWake, &ReceiverEpoch))
    {
        return false;
    }

    if (ReceiverToWake != nullptr)
    {
        WorkerControl* Worker = ChannelRuntimeBridge::GetCurrentWorker(); // Active OS worker thread control block resolved from TLS

        ChannelRuntimeBridge::WakeTaskForEpoch(Worker, ReceiverToWake, ReceiverEpoch);
    }

    return true;
}

//---------------------------------
// Public lock-free non-blocking MPMC ring buffer receive
template <typename ItemType, uint32_t Capacity> bool TaskChannel<ItemType, Capacity>::TryReceive(ItemType* OutValue)
{
    TaskContext* SenderToWake = nullptr; // Blocked sender popped after freeing a channel slot

    if (!this->TryReceiveCore(OutValue, false, &SenderToWake))
    {
        return false;
    }

    if (SenderToWake != nullptr)
    {
        WorkerControl* Worker = ChannelRuntimeBridge::GetCurrentWorker(); // Active OS worker thread control block resolved from TLS

        ChannelRuntimeBridge::WakeTask(Worker, SenderToWake);
    }

    return true;
}

//---------------------------------
// Lock-free readiness check used by ChannelSelect::WaitAny before parking
template <typename ItemType, uint32_t Capacity> bool TaskChannel<ItemType, Capacity>::IsReadyOrClosed()
{
    if (__atomic_load_n(&this->Closed, __ATOMIC_ACQUIRE) != 0)
    {
        return true;
    }

    uint64_t Pos = __atomic_load_n(&this->Head, __ATOMIC_RELAXED); // Monotonic 64-bit ring-buffer slot sequence position
    uint64_t Seq = __atomic_load_n(&this->Slots[Pos & (Capacity - 1U)].Sequence, __ATOMIC_ACQUIRE); // Per-slot Vyukov atomic sequence stamp

    return (static_cast<int64_t>(Seq) - static_cast<int64_t>(Pos + 1ULL)) >= 0;
}

//---------------------------------
// Atomically registers a ChannelSelect wait node under WaitQueueBusy (zero lost wakeups)
template <typename ItemType, uint32_t Capacity>
bool TaskChannel<ItemType, Capacity>::TryRegisterSelectWaiter(ReceiverWaitNode* Node, SelectTicket* Ticket)
{
    if (Node == nullptr || Ticket == nullptr)
    {
        return false;
    }

    if (__atomic_load_n(&Ticket->Claimed, __ATOMIC_ACQUIRE) != 0)
    {
        return false;
    }

    this->AcquireWaitQueue();

    if (__atomic_load_n(&Ticket->Claimed, __ATOMIC_ACQUIRE) != 0)
    {
        this->ReleaseWaitQueue();

        return false;
    }

    if (this->IsReadyOrClosed())
    {
        uint32_t Expected = 0; // Expected atomic value for compare-exchange

        if (__atomic_compare_exchange_n(&Ticket->Claimed, &Expected, 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            __atomic_store_n(&Ticket->WinningChannelIndex, Node->ChannelIndex, __ATOMIC_RELEASE);
        }

        this->ReleaseWaitQueue();

        return false;
    }

    __atomic_store_n(&Node->Active, 1U, __ATOMIC_RELEASE);

    this->EnqueueReceiverNodeLocked(Node);

    this->ReleaseWaitQueue();

    return true;
}

//---------------------------------
// Unlinks and deactivates a losing ChannelSelect wait node safely before stack unwind
template <typename ItemType, uint32_t Capacity> void TaskChannel<ItemType, Capacity>::UnregisterSelectWaiter(ReceiverWaitNode* Node)
{
    if (Node == nullptr)
    {
        return;
    }

    this->AcquireWaitQueue();

    __atomic_store_n(&Node->Active, 0U, __ATOMIC_RELEASE);

    ReceiverWaitNode* Prev = nullptr;            // Preceding waiter node tracked while unlinking a cancelled Select node
    ReceiverWaitNode* Curr = this->RecvWaitHead; // Current waiter node inspected while unlinking from RecvWaitHead

    while (Curr != nullptr)
    {
        if (Curr == Node)
        {
            if (Prev != nullptr)
            {
                Prev->Next = Curr->Next;
            }
            else
            {
                this->RecvWaitHead = Curr->Next;
            }

            if (this->RecvWaitTail == Curr)
            {
                this->RecvWaitTail = Prev;
            }

            Curr->Next = nullptr;
            break;
        }

        Prev = Curr;
        Curr = Curr->Next;
    }

    this->ReleaseWaitQueue();
}

#endif
