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
// Architectural Layer: Channel Wakeup Bridge & ChannelSelect::WaitAny Multiplexer
// Purpose: Implements epoch-guarded task wakeups and stack-allocated multi-channel event multiplexing across up to 16 channels.

#include "TaskSync.hpp"
#include "SchedulerEngine.hpp"

//---------------------------------
// Resolves the calling OS worker thread from TEB TLS
WorkerControl* ChannelRuntimeBridge::GetCurrentWorker()
{
    return SchedulerEngine::GetCurrentWorkerFromTls();
}


//---------------------------------
// Yields the calling worker cleanly
void ChannelRuntimeBridge::YieldCurrent(WorkerControl* Worker)
{
    if (Worker != nullptr && Worker->OwnerEngine != nullptr)
    {
        Worker->OwnerEngine->YieldCurrentTask();
    }
}


//---------------------------------
// Waits for TargetTask to finish parking off-CPU, then marks Running & submits onto engine
void ChannelRuntimeBridge::WakeTask(WorkerControl* CallerWorker, TaskContext* TargetTask)
{
    if (TargetTask == nullptr)
    {
        return;
    }

    while (__atomic_load_n(&TargetTask->OnCpu, __ATOMIC_ACQUIRE) != 0)
    {
        __asm__ __volatile__("pause" ::: "memory");
    }

    __atomic_store_n(&TargetTask->State, TaskState::Running, __ATOMIC_RELEASE);

    if (CallerWorker != nullptr && CallerWorker->OwnerEngine != nullptr)
    {
        CallerWorker->OwnerEngine->SubmitTask(TargetTask);

        return;
    }

    WorkerControl* Current = SchedulerEngine::GetCurrentWorkerFromTls(); // Currently executing user-space TaskContext on this worker

    if (Current != nullptr && Current->OwnerEngine != nullptr)
    {
        Current->OwnerEngine->SubmitTask(TargetTask);

        return;
    }

    SchedulerEngine* FallbackEngine =
        __atomic_load_n(&TargetTask->LastEngine, __ATOMIC_ACQUIRE); // Last SchedulerEngine executing target task used for fallback wakeup

    if (FallbackEngine != nullptr)
    {
        FallbackEngine->SubmitTask(TargetTask);
    }
}


//---------------------------------
// Epoch-guarded wakeup: aborts safely if TargetTask cancelled parking and moved on
void ChannelRuntimeBridge::WakeTaskForEpoch(WorkerControl* CallerWorker, TaskContext* TargetTask, uint32_t ExpectedEpoch)
{
    if (TargetTask == nullptr)
    {
        return;
    }

    while (__atomic_load_n(&TargetTask->OnCpu, __ATOMIC_ACQUIRE) != 0)
    {
        if (__atomic_load_n(&TargetTask->ParkEpoch, __ATOMIC_ACQUIRE) != ExpectedEpoch)
        {
            return;
        }

        __asm__ __volatile__("pause" ::: "memory");
    }

    uint32_t EpochCheck = ExpectedEpoch; // Expected ParkEpoch value verified via atomic CAS before wakeup

    if (!__atomic_compare_exchange_n(&TargetTask->ParkEpoch, &EpochCheck, ExpectedEpoch + 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        return;
    }

    __atomic_store_n(&TargetTask->State, TaskState::Running, __ATOMIC_RELEASE);

    if (CallerWorker != nullptr && CallerWorker->OwnerEngine != nullptr)
    {
        CallerWorker->OwnerEngine->SubmitTask(TargetTask);

        return;
    }

    WorkerControl* Current = SchedulerEngine::GetCurrentWorkerFromTls(); // Currently executing user-space TaskContext on this worker

    if (Current != nullptr && Current->OwnerEngine != nullptr)
    {
        Current->OwnerEngine->SubmitTask(TargetTask);

        return;
    }

    SchedulerEngine* FallbackEngine =
        __atomic_load_n(&TargetTask->LastEngine, __ATOMIC_ACQUIRE); // Last SchedulerEngine executing target task used for fallback wakeup

    if (FallbackEngine != nullptr)
    {
        FallbackEngine->SubmitTask(TargetTask);
    }
}


//---------------------------------
// Waits across multiple heterogeneous channels and returns the index of the first ready channel
int32_t ChannelSelect::WaitAny(IChannelSelectable** Channels, uint32_t ChannelCount)
{
    if (Channels == nullptr || ChannelCount == 0 || ChannelCount > ChannelSelect::MaxSelectChannels)
    {
        return -1;
    }

    while (true)
    {
        WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

        if (Worker == nullptr || Worker->OwnerEngine == nullptr || Worker->CurrentTask == nullptr)
        {
            return -1;
        }

        for (uint32_t Index = 0; Index < ChannelCount; Index++) // Zero-based loop iteration index
        {
            if (Channels[Index] != nullptr && Channels[Index]->IsReadyOrClosed())
            {
                return static_cast<int32_t>(Index);
            }
        }

        Worker->OwnerEngine->DisablePreemption();

        uint32_t CurrentEpoch = __atomic_add_fetch(&Worker->CurrentTask->ParkEpoch, 1U,
                                                   __ATOMIC_SEQ_CST); // Incremented per-task ParkEpoch preventing stale wakeup races

        SelectTicket Ticket = {}; // Stack-allocated atomic arbitration ticket for ChannelSelect

        Ticket.Claimed             = 0;
        Ticket.WinningChannelIndex = -1;
        Ticket.ParkEpoch           = CurrentEpoch;
        Ticket.WaitingTask         = Worker->CurrentTask;

        ReceiverWaitNode WaitNodes[ChannelSelect::MaxSelectChannels]; // Stack-allocated array of intrusive Select waiter nodes

        bool     Registered[ChannelSelect::MaxSelectChannels] = {}; // Per-channel flags tracking active Select waiter registrations
        uint32_t NonNullChannels                              = 0;  // Count of non-null channels passed to ChannelSelect::WaitAny
        uint32_t RegisteredCount                              = 0;  // Count of channels where this task registered a ReceiverWaitNode

        __atomic_store_n(&Worker->CurrentTask->Next, nullptr, __ATOMIC_RELEASE);
        __atomic_store_n(&Worker->CurrentTask->WakeupTimeUs, 0ULL, __ATOMIC_RELEASE);
        __atomic_store_n(&Worker->CurrentTask->IsParking, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&Worker->CurrentTask->State, TaskState::Blocked, __ATOMIC_RELEASE);

        for (uint32_t Index = 0; Index < ChannelCount; Index++) // Zero-based loop iteration index
        {
            WaitNodes[Index].DirectTask   = nullptr;
            WaitNodes[Index].Ticket       = &Ticket;
            WaitNodes[Index].ChannelIndex = static_cast<int32_t>(Index);
            WaitNodes[Index].ParkEpoch    = CurrentEpoch;
            WaitNodes[Index].Active       = 1;
            WaitNodes[Index].Next         = nullptr;

            if (Channels[Index] != nullptr)
            {
                NonNullChannels++;

                if (Channels[Index]->TryRegisterSelectWaiter(&WaitNodes[Index], &Ticket))
                {
                    Registered[Index] = true;
                    RegisteredCount++;
                }
                else
                {
                    break;
                }
            }
        }

        if (__atomic_load_n(&Ticket.Claimed, __ATOMIC_ACQUIRE) == 0 && NonNullChannels > 0 && RegisteredCount == NonNullChannels)
        {
            Worker->OwnerEngine->YieldCurrentTask();
        }
        else
        {
            __atomic_add_fetch(&Worker->CurrentTask->ParkEpoch, 1U, __ATOMIC_SEQ_CST);

            __atomic_store_n(&Worker->CurrentTask->IsParking, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&Worker->CurrentTask->State, TaskState::Running, __ATOMIC_RELEASE);
        }

        for (uint32_t Index = 0; Index < ChannelCount; Index++) // Zero-based loop iteration index
        {
            if (Registered[Index] && Channels[Index] != nullptr)
            {
                Channels[Index]->UnregisterSelectWaiter(&WaitNodes[Index]);
            }
        }

        WorkerControl* ExitWorker = SchedulerEngine::GetCurrentWorkerFromTls(); // OS worker thread control block exiting ChannelSelect

        if (ExitWorker != nullptr && ExitWorker->OwnerEngine != nullptr)
        {
            ExitWorker->OwnerEngine->EnablePreemption();
        }

        int32_t Winner = __atomic_load_n(&Ticket.WinningChannelIndex,
                                         __ATOMIC_ACQUIRE); // 0-based index of the winning ready channel in ChannelSelect::WaitAny

        if (Winner >= 0)
        {
            return Winner;
        }
    }
}
