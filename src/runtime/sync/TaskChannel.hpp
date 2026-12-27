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
// Architectural Layer: Bounded Lock-Free Vyukov MPMC CSP Channel Template
// Purpose: Declares typed multi-producer/multi-consumer ring channels supporting blocking Send/Receive, non-blocking TrySend/TryReceive, and Select.

#ifndef TASK_CHANNEL_HPP
#define TASK_CHANNEL_HPP

#include "TaskSync.hpp"

// Composite Task Channel type definition
template <typename ItemType, uint32_t Capacity> class TaskChannel : public IChannelSelectable
{
    static_assert((Capacity >= 2) && ((Capacity & (Capacity - 1)) == 0), "TaskChannel Capacity must be a power of 2 >= 2");

private:
    // Cache-line-aligned intra-process Vyukov MPMC ring slot with sequence counter
    struct alignas(64) ChannelSlot
    {
        volatile uint64_t Sequence; // Per-slot atomic Vyukov sequence number synchronizing producers and consumers

        ItemType Data; // Stored message payload inside the ring buffer slot
    };

    alignas(64) volatile uint64_t Head;          // Cache-line-aligned atomic consumer dequeue index
    alignas(64) volatile uint64_t Tail;          // Cache-line-aligned atomic producer enqueue index
    alignas(64) volatile uint8_t Closed;         // Cache-line-aligned atomic closed flag (1 = closed)
    alignas(64) volatile uint32_t WaitQueueBusy; // Cache-line-aligned TTAS spinlock protecting waiter linked lists
    TaskContext*      SendWaitHead;              // FIFO queue head of senders blocked on a full channel
    TaskContext*      SendWaitTail;              // FIFO queue tail of senders blocked on a full channel
    ReceiverWaitNode* RecvWaitHead;              // FIFO queue head of receivers or Select waiters blocked on an empty channel
    ReceiverWaitNode* RecvWaitTail;              // FIFO queue tail of receivers or Select waiters blocked on an empty channel
    ChannelSlot       Slots[Capacity];           // Power-of-2 ring buffer array of sequence-numbered Vyukov slots

    void AcquireWaitQueue();

    void ReleaseWaitQueue();

    void EnqueueSenderLocked(TaskContext* Sender);

    TaskContext* PopBlockedSender(bool AlreadyLocked);

    void EnqueueReceiverNodeLocked(ReceiverWaitNode* Node);

    TaskContext* PopReadyReceiver(bool AlreadyLocked, uint32_t* OutEpoch);

    void WakeAllWaitersOnClose(WorkerControl* CallerWorker);

    bool TrySendCore(const ItemType& Value, bool AlreadyLocked, TaskContext** OutReceiverToWake, uint32_t* OutReceiverEpoch);

    bool TryReceiveCore(ItemType* OutValue, bool AlreadyLocked, TaskContext** OutSenderToWake);

public:
    void Initialize();

    void Close();

    bool Send(const ItemType& Value);

    bool TrySend(const ItemType& Value);

    bool Receive(ItemType* OutValue);

    bool TryReceive(ItemType* OutValue);

    virtual bool IsReadyOrClosed() override;

    virtual bool TryRegisterSelectWaiter(ReceiverWaitNode* Node, SelectTicket* Ticket) override;

    virtual void UnregisterSelectWaiter(ReceiverWaitNode* Node) override;
};

#include "TaskChannelQueue.inl"
#include "TaskChannelBlocking.inl"
#include "TaskChannelSelect.inl"

#endif
