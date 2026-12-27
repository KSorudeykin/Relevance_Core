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
// Architectural Layer: Task Stack Initialization & Worker Control Implementation
// Purpose: Allocates NUMA-local guarded task stacks, builds ABI-specific initial return frames, and manages per-worker telemetry counters.

#include "TaskAndWorker.hpp"
#include "SchedulerEngine.hpp"

extern "C" void TaskBootstrapEntry();


//---------------------------------
// Resets cycle-accurate switch, steal, and safepoint telemetry counters
void WorkerTelemetry::Reset()
{
    this->SwitchCount             = 0;
    this->TotalSwitchCycles       = 0;
    this->MinSwitchCycles         = ~0ULL;
    this->MaxSwitchCycles         = 0;
    this->StealCount              = 0;
    this->TotalStealCycles        = 0;
    this->CooperativePreemptCount = 0;
    this->DeferredPreemptCount    = 0;
}


//---------------------------------
// Records elapsed TSC cycles for a single context switch
void WorkerTelemetry::RecordSwitchCycles(uint64_t ElapsedCycles)
{
    this->SwitchCount++;
    this->TotalSwitchCycles += ElapsedCycles;

    if (ElapsedCycles < this->MinSwitchCycles)
    {
        this->MinSwitchCycles = ElapsedCycles;
    }

    if (ElapsedCycles > this->MaxSwitchCycles)
    {
        this->MaxSwitchCycles = ElapsedCycles;
    }
}


//---------------------------------
// Records elapsed TSC cycles for a work-stealing attempt
void WorkerTelemetry::RecordStealCycles(uint64_t ElapsedCycles)
{
    this->StealCount++;
    this->TotalStealCycles += ElapsedCycles;
}


//---------------------------------
// Increments count of cooperative safepoint preemptions on this worker
void WorkerTelemetry::RecordCooperativePreempt()
{
    __atomic_add_fetch(&this->CooperativePreemptCount, 1, __ATOMIC_RELAXED);
}


//---------------------------------
// Increments count of safepoints deferred due to PreemptDisabled or active stack unwinding
void WorkerTelemetry::RecordDeferredPreempt()
{
    __atomic_add_fetch(&this->DeferredPreemptCount, 1, __ATOMIC_RELAXED);
}


//---------------------------------
// Allocates NUMA-local stack with 4 KB NoAccess + 12 KB Guard & ABI-specific initial frame
void TaskContext::Initialize(uint32_t Id, uint8_t TaskPriority, uint8_t NumaNode, void (*Function)(void*), void* Argument, size_t StackSize)
{
    this->TaskId            = Id;
    this->ParkEpoch         = 0;
    this->PreemptDisabled   = 0;
    this->Priority          = TaskPriority;
    this->PreferredNumaNode = NumaNode;
    this->EntryFn           = Function;
    this->EntryArg          = Argument;
    this->Next              = nullptr;
    this->LastEngine        = nullptr;
    this->WakeupTimeUs      = 0;
    this->State             = TaskState::Ready;
    this->OnCpu             = 0;
    this->IsParking         = 0;
    this->ReservedPad[0]    = 0;
    this->ReservedPad[1]    = 0;
    this->ReservedPad[2]    = 0;

    this->ExceptionState.CaughtExceptions   = nullptr;
    this->ExceptionState.UncaughtExceptions = 0;

    constexpr size_t kNoAccessBytes  = 4096ULL;                          // 4 KB PAGE_NOACCESS hard-trap page at bottom of task stack
    constexpr size_t kGuardPageBytes = 12288ULL;                         // 12 KB PAGE_GUARD tripwire zone directly above the NoAccess page
    constexpr size_t kTotalGuard     = kNoAccessBytes + kGuardPageBytes; // Combined 16 KB hardware stack overflow guard region
    size_t           EffectiveStack  = (StackSize < 65536ULL) ? 65536ULL : StackSize;
    size_t           AlignedUsable   = (EffectiveStack + 4095ULL) & ~4095ULL; // Requested usable stack size rounded up to 4 KB page boundary
    size_t           TotalAllocBytes = AlignedUsable + kTotalGuard; // Total virtual memory bytes reserved for usable stack + 16 KB guard

    uint8_t* RawStack = static_cast<uint8_t*>(
        OsAPI::AllocNumaPages(TotalAllocBytes, NumaNode)); // Base virtual address of NUMA-allocated task stack with 16 KB guard

    if (RawStack == nullptr)
    {
        this->DeallocStack = 0;
        this->StackLimit   = 0;
        this->StackBase    = 0;
        this->Rsp          = 0;

        return;
    }

    OsAPI::ProtectPages(RawStack, kNoAccessBytes, OsAPI::PageProtect::NoAccess);
    OsAPI::ProtectPages(RawStack + kNoAccessBytes, kGuardPageBytes, OsAPI::PageProtect::Guard);

    this->DeallocStack = reinterpret_cast<uint64_t>(RawStack);
    this->StackLimit   = this->DeallocStack + kTotalGuard;
    this->StackBase    = this->DeallocStack + TotalAllocBytes;

    uint64_t EntryAddr = reinterpret_cast<uint64_t>(&TaskBootstrapEntry); // Instruction address of TaskBootstrapEntry trampoline

#ifdef _WIN32
    // Windows x64 ABI frame: 168B XMM/MXCSR + 64B GPRs + 64B shadow/return = 296B
    uint8_t* FrameBase =
        reinterpret_cast<uint8_t*>(this->StackBase - 296ULL); // Initial top-of-stack register frame pointer for new TaskContext

    volatile uint64_t* FrameWords =
        reinterpret_cast<volatile uint64_t*>(FrameBase); // 64-bit word view of initial ABI register frame on task stack

    for (uint32_t Slot = 0; Slot < 37; Slot++) // Target Vyukov ring buffer slot pointer
    {
        if (Slot == 20)
        {
            FrameWords[Slot] = 0x1F80ULL;
        }

        else if (Slot == 29)
        {
            FrameWords[Slot] = EntryAddr;
        }
        else
        {
            FrameWords[Slot] = 0ULL;
        }
    }

#else
    // System V AMD64 ABI frame: 16B MXCSR/x87 + 48B GPRs + 8B return address = 72B
    uint8_t* FrameBase =
        reinterpret_cast<uint8_t*>(this->StackBase - 80ULL); // Initial top-of-stack register frame pointer for new TaskContext

    volatile uint64_t* FrameWords =
        reinterpret_cast<volatile uint64_t*>(FrameBase); // 64-bit word view of initial ABI register frame on task stack

    for (uint32_t Slot = 0; Slot < 9; Slot++) // Target Vyukov ring buffer slot pointer
    {
        if (Slot == 0)
        {
            FrameWords[Slot] = 0x1F80ULL;
        }

        else if (Slot == 8)
        {
            FrameWords[Slot] = EntryAddr;
        }
        else
        {
            FrameWords[Slot] = 0ULL;
        }
    }

#endif

    __asm__ __volatile__("" ::: "memory");

    this->Rsp = reinterpret_cast<uint64_t>(FrameBase);

    __asm__ __volatile__("" ::: "memory");
}


//---------------------------------
// Releases the task's NUMA-allocated stack memory
void TaskContext::Destroy()
{
    if (this->DeallocStack != 0)
    {
        size_t TotalBytes = static_cast<size_t>(this->StackBase - this->DeallocStack); // Byte size of Total buffer or structure

        OsAPI::FreePages(reinterpret_cast<void*>(this->DeallocStack), TotalBytes);
        this->DeallocStack = 0;
        this->StackLimit   = 0;
        this->StackBase    = 0;
        this->Rsp          = 0;
    }
}


//---------------------------------
// Initializes per-worker control block, telemetry, and embedded IdleTask
void WorkerControl::Initialize(uint32_t Index, uint8_t NodeId, SchedulerEngine* Engine, TriangularRunQueue* Queue)
{
    this->PreemptRequested      = 0;
    this->IsIdle                = 1;
    this->NumaNodeId            = NodeId;
    this->InContextSwitch       = 0;
    this->WakeSignal            = 0;
    this->WorkerIndex           = Index;
    this->OwnerEngine           = Engine;
    this->LocalQueue            = Queue;
    this->CurrentTask           = &this->IdleTask;
    this->PrevTaskToRequeue     = nullptr;
    this->SleepInboxHead        = nullptr;
    this->SleepListHead         = nullptr;
    this->QuantumId             = 0;
    this->QuantumStartUs        = 0;
    this->LastObservedQid       = 0;
    this->PendingSwitchStartTsc = 0;
    this->ThreadHandle          = nullptr;

    this->Telemetry.Reset();

    this->IdleTask.TaskId            = 0xFFFF0000U | Index;
    this->IdleTask.ParkEpoch         = 0;
    this->IdleTask.PreemptDisabled   = 0;
    this->IdleTask.Priority          = 0xFF;
    this->IdleTask.PreferredNumaNode = NodeId;
    this->IdleTask.EntryFn           = nullptr;
    this->IdleTask.EntryArg          = nullptr;
    this->IdleTask.Next              = nullptr;
    this->IdleTask.LastEngine        = Engine;
    this->IdleTask.WakeupTimeUs      = 0;
    this->IdleTask.State             = TaskState::Running;
    this->IdleTask.OnCpu             = 1;
    this->IdleTask.IsParking         = 0;
    this->IdleTask.ReservedPad[0]    = 0;
    this->IdleTask.ReservedPad[1]    = 0;
    this->IdleTask.ReservedPad[2]    = 0;
    this->IdleTask.Rsp               = 0;
    this->IdleTask.StackBase         = 0;
    this->IdleTask.StackLimit        = 0;
    this->IdleTask.DeallocStack      = 0;

    this->IdleTask.ExceptionState.CaughtExceptions   = nullptr;
    this->IdleTask.ExceptionState.UncaughtExceptions = 0;
}


//---------------------------------
// Atomically flags this worker for preemption on its next cooperative safepoint
void WorkerControl::RequestPreempt()
{
    __atomic_store_n(&this->PreemptRequested, 1, __ATOMIC_RELEASE);
}


//---------------------------------
// Atomically clears and returns whether a preemption request was pending
bool WorkerControl::ConsumePreempt()
{
    return (__atomic_exchange_n(&this->PreemptRequested, 0, __ATOMIC_ACQ_REL) != 0);
}


//---------------------------------
// Sub-microsecond futex/WaitOnAddress wakeup when this worker is parked in idle state
void WorkerControl::SignalWake()
{
    __atomic_add_fetch(&this->WakeSignal, 1U, __ATOMIC_SEQ_CST);

    if (__atomic_load_n(&this->IsIdle, __ATOMIC_ACQUIRE) != 0)
    {
        OsAPI::FutexWakeOne32(&this->WakeSignal);
    }
}
