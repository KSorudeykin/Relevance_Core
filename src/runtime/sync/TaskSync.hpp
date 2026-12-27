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
// Architectural Layer: Cooperative Mutex & Multi-Channel Select Interfaces
// Purpose: Declares TaskMutex, ChannelRuntimeBridge, IChannelSelectable, and zero-allocation ChannelSelect::WaitAny.

#ifndef TASK_SYNC_HPP
#define TASK_SYNC_HPP

#include "TaskAndWorker.hpp"

// Cooperative atomic CAS mutex parking contended tasks on a FIFO queue
class TaskMutex
{
private:
    volatile uint32_t State;     // Atomic execution lifecycle state (Ready, Running, Blocked, Finishing, Finished)
    volatile uint32_t QueueBusy; // TTAS spinlock serializing TaskMutex waiter queue operations
    TaskContext*      OwnerTask; // Pointer to user-space task control block and guarded stack
    TaskContext*      WaitHead;  // Pointer to user-space task control block and guarded stack
    TaskContext*      WaitTail;  // Pointer to user-space task control block and guarded stack

    void AcquireQueue();

    void ReleaseQueue();

public:
    void Initialize();

    void Lock();

    void Unlock();
};

// Non-template scheduler bridge decoupling TaskChannel from SchedulerEngine headers
class ChannelRuntimeBridge
{
public:
    static WorkerControl* GetCurrentWorker();

    static void YieldCurrent(WorkerControl* Worker);

    static void WakeTask(WorkerControl* CallerWorker, TaskContext* TargetTask);

    static void WakeTaskForEpoch(WorkerControl* CallerWorker, TaskContext* TargetTask, uint32_t ExpectedEpoch);
};

// Stack-allocated atomic arbitration ticket shared across ChannelSelect::WaitAny channels
struct SelectTicket
{
    volatile uint32_t Claimed;             // Atomic arbitration flag (0 = unclaimed, 1 = claimed by winning channel)
    int32_t           WinningChannelIndex; // Zero-based index of the channel that won ChannelSelect::WaitAny
    uint32_t          ParkEpoch;           // Monotonic epoch counter preventing stale or duplicate channel wakeups
    TaskContext*      WaitingTask;         // Pointer to user-space task control block and guarded stack
};

// Intrusive waiter node linking a blocked Receive() or Select() caller into a channel
struct ReceiverWaitNode
{
    TaskContext*      DirectTask;   // Pointer to user-space task control block and guarded stack
    SelectTicket*     Ticket;       // Stack-allocated atomic arbitration ticket for ChannelSelect
    int32_t           ChannelIndex; // Channel index associated with this intrusive ReceiverWaitNode
    uint32_t          ParkEpoch;    // Monotonic epoch counter preventing stale or duplicate channel wakeups
    volatile uint32_t Active;       // Atomic flag indicating whether this node is currently linked in queue
    ReceiverWaitNode* Next;         // Intrusive singly-linked list pointer for run queues, sleep lists, and wait queues
};

// Type-erased channel interface enabling heterogeneous ChannelSelect::WaitAny polling
class IChannelSelectable
{
protected:
    ~IChannelSelectable() = default; // default component field

public:
    virtual bool IsReadyOrClosed()                                                     = 0;
    virtual bool TryRegisterSelectWaiter(ReceiverWaitNode* Node, SelectTicket* Ticket) = 0;
    virtual void UnregisterSelectWaiter(ReceiverWaitNode* Node)                        = 0;
};

// Zero-allocation multi-channel WaitAny multiplexer watching up to 16 channels
class ChannelSelect
{
public:
    static constexpr uint32_t MaxSelectChannels = 16; // Maximum number of channels monitored simultaneously by WaitAny (16)

    static int32_t WaitAny(IChannelSelectable** Channels, uint32_t ChannelCount);
};

#endif
