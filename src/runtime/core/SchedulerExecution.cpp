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
// Architectural Layer: Context Switch Execution & Preemption Guard Logic
// Purpose: Executes cooperative yields, coordinates local/remote work-stealing with RDTSC timing, and preserves nested PreemptDisabled guards.

#include "SchedulerEngine.hpp"
#include "NumaCluster.hpp"

//---------------------------------
// Checks L1 preemption flag (~0.5 ns), guards per-task PreemptDisabled & unwinding, & yields
void SchedulerEngine::PollPreemption(WorkerControl* Worker)
{
    if (Worker == nullptr || __atomic_load_n(&Worker->InContextSwitch, __ATOMIC_ACQUIRE) != 0)
    {
        return;
    }

    if (__builtin_expect(__atomic_load_n(&Worker->PreemptRequested, __ATOMIC_RELAXED) != 0, 0))
    {
        TaskContext* Current =
            __atomic_load_n(&Worker->CurrentTask, __ATOMIC_ACQUIRE); // Currently executing user-space TaskContext on this worker

        if (Current != nullptr && __atomic_load_n(&Current->PreemptDisabled, __ATOMIC_RELAXED) <= 0 &&
            !ExceptionAbi::IsCurrentlyUnwinding())
        {
            if (Worker->ConsumePreempt())
            {
                Worker->Telemetry.RecordCooperativePreempt();

                this->YieldCurrentTask();
            }
        }
        else
        {
            Worker->Telemetry.RecordDeferredPreempt();
        }
    }
}


//---------------------------------
// Increments the calling task's preemption-disable guard counter (survives cross-core steals)
void SchedulerEngine::DisablePreemption()
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker != nullptr && Worker->CurrentTask != nullptr)
    {
        __atomic_add_fetch(&Worker->CurrentTask->PreemptDisabled, 1, __ATOMIC_SEQ_CST);
    }
}


//---------------------------------
// Decrements the calling task's guard counter and polls if a preemption was deferred
void SchedulerEngine::EnablePreemption()
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->CurrentTask == nullptr)
    {
        return;
    }

    TaskContext* Current = Worker->CurrentTask; // Pointer to the currently executing TaskContext

    if (__atomic_load_n(&Current->PreemptDisabled, __ATOMIC_ACQUIRE) > 0)
    {
        if (__atomic_sub_fetch(&Current->PreemptDisabled, 1, __ATOMIC_SEQ_CST) == 0)
        {
            this->PollPreemption(Worker);
        }
    }
}


//---------------------------------
// Externally signals a target worker via a single atomic byte store (~10 ns)
void SchedulerEngine::RequestWorkerPreempt(WorkerControl* Target)
{
    if (Target != nullptr)
    {
        Target->RequestPreempt();
    }
}

//---------------------------------
// Parks the calling task into the worker's sleep list until Microseconds elapses
__attribute__((noinline)) void SchedulerEngine::TaskSleepUs(uint64_t Microseconds)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->CurrentTask == nullptr)
    {
        return;
    }

    TaskContext* Current = Worker->CurrentTask; // Pointer to the currently executing TaskContext

    __atomic_add_fetch(&Current->PreemptDisabled, 1, __ATOMIC_SEQ_CST);

    __atomic_store_n(&Current->WakeupTimeUs, this->TimerWatchdog.NowUs() + Microseconds, __ATOMIC_RELEASE);
    __atomic_store_n(&Current->IsParking, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&Current->State, TaskState::Blocked, __ATOMIC_RELEASE);

    this->YieldCurrentTask();

    this->EnablePreemption();
}

//---------------------------------
// Releases outgoing task OnCpu flag, records latency, and re-enqueues/parks lock-free
__attribute__((noinline)) void SchedulerEngine::FinishContextSwitch(WorkerControl* Worker)
{
    uint64_t SwitchEndTsc = Watchdog::ReadHardwareTsc(); // Hardware RDTSC timestamp captured immediately after context switch

    if (Worker == nullptr || Worker->LocalQueue == nullptr)
    {
        return;
    }

    if (Worker->PendingSwitchStartTsc != 0 && SwitchEndTsc >= Worker->PendingSwitchStartTsc)
    {
        Worker->Telemetry.RecordSwitchCycles(SwitchEndTsc - Worker->PendingSwitchStartTsc);
        Worker->PendingSwitchStartTsc = 0;
    }

    TaskContext* Previous = __atomic_exchange_n(&Worker->PrevTaskToRequeue, nullptr,
                                                __ATOMIC_ACQ_REL); // Outgoing TaskContext processed by FinishContextSwitch after stack swap

    if (Previous != nullptr)
    {
        if (Previous == &Worker->IdleTask)
        {
            __atomic_store_n(&Previous->OnCpu, 0, __ATOMIC_RELEASE);

            return;
        }

        uint8_t WasParking = __atomic_exchange_n(&Previous->IsParking, 0,
                                                 __ATOMIC_ACQ_REL); // Non-zero if outgoing task transitioned into Blocked wait/sleep state

        TaskState PrevState = __atomic_load_n(&Previous->State, __ATOMIC_ACQUIRE); // Lifecycle TaskState sampled from outgoing TaskContext

        if (WasParking != 0)
        {
            uint64_t WakeUs = __atomic_load_n(&Previous->WakeupTimeUs,
                                              __ATOMIC_ACQUIRE); // Target monotonic wakeup timestamp in microseconds for sleeping task

            if (WakeUs > 0)
            {
                TaskContext* ExpectedHead =
                    __atomic_load_n(&Worker->SleepInboxHead, __ATOMIC_RELAXED); // Expected atomic list head pointer for lock-free CAS push

                do
                {
                    __atomic_store_n(&Previous->Next, ExpectedHead, __ATOMIC_RELAXED);
                } while (!__atomic_compare_exchange_n(&Worker->SleepInboxHead, &ExpectedHead, Previous, true, __ATOMIC_RELEASE,

                                                      __ATOMIC_RELAXED));
            }

            __atomic_store_n(&Previous->OnCpu, 0, __ATOMIC_RELEASE);
        }

        else if (PrevState == TaskState::Running)
        {
            __atomic_store_n(&Previous->OnCpu, 0, __ATOMIC_RELEASE);

            Worker->LocalQueue->Enqueue(Previous);
        }

        else if (PrevState == TaskState::Finishing)
        {
            __atomic_store_n(&Previous->OnCpu, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&Previous->State, TaskState::Finished, __ATOMIC_RELEASE);
        }
        else
        {
            __atomic_store_n(&Previous->OnCpu, 0, __ATOMIC_RELEASE);
        }
    }
}

//---------------------------------
// Switches to local task, steals lock-free with RDTSC telemetry, and guards switch
__attribute__((noinline)) void SchedulerEngine::YieldCurrentTask()
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->LocalQueue == nullptr)
    {
        return;
    }

    __atomic_store_n(&Worker->InContextSwitch, 1, __ATOMIC_SEQ_CST);

    TaskContext* Current =
        __atomic_load_n(&Worker->CurrentTask, __ATOMIC_ACQUIRE); // Currently executing user-space TaskContext on this worker

    if (Current == nullptr)
    {
        __atomic_store_n(&Worker->InContextSwitch, 0, __ATOMIC_SEQ_CST);

        return;
    }

    TaskContext* Next = Worker->LocalQueue->DequeueNext(Current); // Next runnable TaskContext selected for context switch

    bool CurrentIsRunnable = (Current != &Worker->IdleTask && // True if target worker is actively executing a non-idle user task
                              __atomic_load_n(&Current->IsParking, __ATOMIC_ACQUIRE) == 0 &&
                              __atomic_load_n(&Current->State, __ATOMIC_ACQUIRE) == TaskState::Running);

    if (Next == nullptr || Next == &Worker->IdleTask)
    {
        uint64_t StealStartTsc = Watchdog::ReadHardwareTsc(); // Hardware RDTSC timestamp captured before work-stealing scan

        TaskContext* Stolen = this->TryStealFromLocalWorkers(Worker); // Runnable TaskContext acquired via lock-free work-stealing

        if (Stolen == nullptr && this->ParentCluster != nullptr)
        {
            Stolen = this->ParentCluster->TryStealFromRemoteNodes(Worker, this->NodeId);
        }

        if (Stolen != nullptr)
        {
            uint64_t StealEndTsc = Watchdog::ReadHardwareTsc(); // Hardware RDTSC timestamp captured after successful work-steal

            if (StealEndTsc >= StealStartTsc)
            {
                Worker->Telemetry.RecordStealCycles(StealEndTsc - StealStartTsc);
            }

            Next = Stolen;
        }

        else if (CurrentIsRunnable)
        {
            __atomic_add_fetch(&Worker->QuantumId, 1, __ATOMIC_RELEASE);

            __atomic_store_n(&Worker->InContextSwitch, 0, __ATOMIC_SEQ_CST);

            return;
        }

        else if (Current != &Worker->IdleTask)
        {
            Next = &Worker->IdleTask;
        }
        else
        {
            __atomic_store_n(&Worker->InContextSwitch, 0, __ATOMIC_SEQ_CST);

            return;
        }
    }

    if (Next == Current)
    {
        if (!CurrentIsRunnable && Current != &Worker->IdleTask)
        {
            Next = &Worker->IdleTask;
        }
        else
        {
            __atomic_add_fetch(&Worker->QuantumId, 1, __ATOMIC_RELEASE);

            __atomic_store_n(&Worker->InContextSwitch, 0, __ATOMIC_SEQ_CST);

            return;
        }
    }

    if (Next != &Worker->IdleTask)
    {
        while (__atomic_load_n(&Next->OnCpu, __ATOMIC_ACQUIRE) != 0)
        {
            __asm__ __volatile__("pause" ::: "memory");
        }
    }

    __atomic_store_n(&Next->OnCpu, 1, __ATOMIC_RELEASE);

    __atomic_store_n(&Worker->IsIdle, (Next == &Worker->IdleTask) ? 1 : 0, __ATOMIC_RELEASE);

    __atomic_store_n(&Worker->PrevTaskToRequeue, Current, __ATOMIC_RELEASE);
    __atomic_store_n(&Worker->CurrentTask, Next, __ATOMIC_RELEASE);
    Worker->PendingSwitchStartTsc = Watchdog::ReadHardwareTsc();

    __atomic_add_fetch(&Worker->QuantumId, 1, __ATOMIC_RELEASE);

    ExceptionAbi::SwapTaskExceptionState(&Current->ExceptionState, &Next->ExceptionState);

    __asm__ __volatile__("" ::: "memory");

    OsAPI::switch_context(Current, Next);

    __asm__ __volatile__("" ::: "memory");

    WorkerControl* ResumedWorker = SchedulerEngine::GetCurrentWorkerFromTls(); // OS worker thread control block after context switch resume

    if (ResumedWorker != nullptr)
    {
        this->FinishContextSwitch(ResumedWorker);

        __atomic_store_n(&ResumedWorker->InContextSwitch, 0, __ATOMIC_SEQ_CST);
    }
}
