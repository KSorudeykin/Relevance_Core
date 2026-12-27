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
// Architectural Layer: Watchdog Timer Loop & Cooperative Preemption Signaling
// Purpose: Periodically drains worker sleep inboxes, re-enqueues expired sleepers, and sets L1 PreemptRequested flags on quantum overrun.

#include "WatchdogWin64.hpp"
#include "SchedulerEngine.hpp"

//---------------------------------
// Periodic high-resolution loop draining lock-free sleep inboxes & signaling safepoints
void Watchdog::RunLoop()
{
    uint64_t InitialTime = this->NowUs(); // Monotonic timestamp sampled when watchdog loop starts

    for (uint32_t Index = 0; Index < this->WorkerCount; Index++) // Zero-based loop iteration index
    {
        WorkerControl* Worker = &this->Workers[Index]; // Pointer to the calling OS worker control block

        Worker->LastObservedQid = __atomic_load_n(&Worker->QuantumId, __ATOMIC_ACQUIRE);
        Worker->QuantumStartUs  = InitialTime;
    }

    while (__atomic_load_n(&this->Running, __ATOMIC_ACQUIRE) != 0)
    {
        OsAPI::WaitHighResTimer(this->TimerHandle, this->PollIntervalUs);

        if (__atomic_load_n(&this->Running, __ATOMIC_ACQUIRE) == 0)
        {
            break;
        }

        uint64_t CurrentTime = this->NowUs(); // Current monotonic timestamp sampled during watchdog poll

        uint32_t ActiveQuantum =
            __atomic_load_n(&this->QuantumUs, __ATOMIC_ACQUIRE); // Active preemption time-slice threshold in microseconds

        for (uint32_t Index = 0; Index < this->WorkerCount; Index++) // Zero-based loop iteration index
        {
            WorkerControl* Worker = &this->Workers[Index]; // Pointer to the calling OS worker control block

            TaskContext* IncomingSleepers = __atomic_exchange_n(&Worker->SleepInboxHead, nullptr, __ATOMIC_ACQ_REL); // Detached lock-free stack of newly parked sleeping tasks

                while (IncomingSleepers != nullptr)
            {
                TaskContext* NextIncoming = IncomingSleepers->Next; // Pointer to user-space task control block and guarded stack

                IncomingSleepers->Next = Worker->SleepListHead;
                Worker->SleepListHead  = IncomingSleepers;
                IncomingSleepers       = NextIncoming;
            }

            TaskContext* PrevNode = nullptr;               // Preceding node tracked while unlinking from sleep list
            TaskContext* CurrNode = Worker->SleepListHead; // Current node inspected while scanning sleep list

            bool WokeAny = false; // True if at least one sleeping task was re-enqueued

            while (CurrNode != nullptr)
            {
                TaskContext* NextNode = CurrNode->Next; // Next intrusive task or waiter node in linked list

                if (CurrentTime >= __atomic_load_n(&CurrNode->WakeupTimeUs, __ATOMIC_ACQUIRE))
                {
                    if (PrevNode != nullptr)
                    {
                        PrevNode->Next = NextNode;
                    }
                    else
                    {
                        Worker->SleepListHead = NextNode;
                    }

                    CurrNode->Next = nullptr;
                    __atomic_store_n(&CurrNode->WakeupTimeUs, 0ULL, __ATOMIC_RELEASE);

                    if (Worker->LocalQueue != nullptr)
                    {
                        Worker->LocalQueue->Enqueue(CurrNode);
                        WokeAny = true;
                    }
                }
                else
                {
                    PrevNode = CurrNode;
                }

                CurrNode = NextNode;
            }

            if (WokeAny)
            {
                Worker->SignalWake();
            }

            if (__atomic_load_n(&Worker->IsIdle, __ATOMIC_ACQUIRE) != 0)
            {
                Worker->QuantumStartUs = CurrentTime;
                continue;
            }

            uint64_t ObservedQid =
                __atomic_load_n(&Worker->QuantumId, __ATOMIC_ACQUIRE); // Current QuantumId sampled from worker to detect quantum progress

            if (ObservedQid != Worker->LastObservedQid)
            {
                Worker->LastObservedQid = ObservedQid;
                Worker->QuantumStartUs  = CurrentTime;
            }

            else if ((CurrentTime - Worker->QuantumStartUs) >= static_cast<uint64_t>(ActiveQuantum))
            {
                if (this->OwnerEngine != nullptr)
                {
                    this->OwnerEngine->RequestWorkerPreempt(Worker);
                }
            }
        }
    }
}
