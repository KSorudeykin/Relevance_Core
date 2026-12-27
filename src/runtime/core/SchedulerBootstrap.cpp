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
// Architectural Layer: Task Entry Trampoline, Guard Trap Wiring, & Fast TLS Lookup
// Purpose: Wraps task execution in C++ exception containment, registers hardware guard traps, and provides ~0.5 ns TEB/TLS worker resolution.

#include "SchedulerEngine.hpp"
#include "NumaCluster.hpp"

#ifdef _WIN32
#include "Win32ABI.hpp"

uint32_t g_GlobalWorkerTlsSlot = 0xFFFFFFFFU; // Process-wide Win32 TLS slot index storing each worker thread WorkerControl pointer

#else

thread_local WorkerControl* t_LinuxWorkerControl =
    nullptr; // Thread-local pointer storing the active WorkerControl block on GNU/Linux workers

#endif

namespace
{
volatile uint32_t g_GuardHandlerInstalled = 0; // Atomic once-flag ensuring the process-wide hardware guard trap is registered once

//---------------------------------
// Checks whether FaultAddr falls inside the current task's 16 KB guard page region
bool IsTaskGuardPageFault(uint64_t FaultAddr)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->CurrentTask == nullptr)
    {
        return false;
    }

    TaskContext* Task = Worker->CurrentTask; // Target user-space TaskContext instance

    if (Task->DeallocStack == 0 || Task->StackLimit == 0)
    {
        return false;
    }

    return (FaultAddr >= Task->DeallocStack && FaultAddr < Task->StackLimit);
}

//---------------------------------
// Cross-platform fatal guard callback invoked by VEH (Win64) or SIGSEGV (Linux)
void OnFatalGuardViolation(uint64_t FaultAddress)
{
#ifdef _WIN32
    if (IsTaskGuardPageFault(FaultAddress))
    {
        OsAPI::TerminateProcessImmediate(0x57AC0F10U);
    }

#else
    (void)IsTaskGuardPageFault(FaultAddress);
    OsAPI::TerminateProcessImmediate(0x57AC0F10U);
#endif
}
} // namespace

//---------------------------------
// Registers the process-wide hardware guard trap and binds WorkerControl* to TLS
void SchedulerEngine::RegisterWorkerTlsAndGuards(WorkerControl* Worker)
{
    uint32_t Expected = 0; // Expected atomic value for compare-exchange

    if (__atomic_compare_exchange_n(&g_GuardHandlerInstalled, &Expected, 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        OsAPI::InstallFatalGuardHandler(&OnFatalGuardViolation);
    }

#ifdef _WIN32
    uint32_t Slot =
        __atomic_load_n(&g_GlobalWorkerTlsSlot, __ATOMIC_ACQUIRE); // Process-wide Win32 TLS slot index storing WorkerControl pointer

    if (Slot == 0xFFFFFFFFU)
    {
        uint32_t NewSlot      = Win32Abi::TlsAlloc(); // Newly allocated Win32 TLS slot index from TlsAlloc()
        uint32_t ExpectedSlot = 0xFFFFFFFFU;          // Sentinel uninitialized TLS slot index (0xFFFFFFFF) for atomic CAS

        if (__atomic_compare_exchange_n(&g_GlobalWorkerTlsSlot, &ExpectedSlot, NewSlot, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            Slot = NewSlot;
        }
        else
        {
            Slot = ExpectedSlot;
        }
    }

    Win32Abi::TlsSetValue(Slot, Worker);
#else
    t_LinuxWorkerControl = Worker;
#endif
}

//---------------------------------
// Global entry point for newly initialized tasks with C++ exception containment
extern "C" __attribute__((noinline, optimize("O0"))) void TaskBootstrapEntry()
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->OwnerEngine == nullptr)
    {
        return;
    }

    SchedulerEngine* Engine = Worker->OwnerEngine; // Pointer to the owning NUMA-node SchedulerEngine

    Engine->FinishContextSwitch(Worker);

    __atomic_store_n(&Worker->InContextSwitch, 0, __ATOMIC_SEQ_CST);

    TaskContext* Current =
        __atomic_load_n(&Worker->CurrentTask, __ATOMIC_ACQUIRE); // Currently executing user-space TaskContext on this worker

    if (Current != nullptr && Current->EntryFn != nullptr)
    {
        try
        {
            Current->EntryFn(Current->EntryArg);
        }
        catch (...)
        {
        }
    }

    if (Current != nullptr)
    {
        __atomic_add_fetch(&Current->PreemptDisabled, 1, __ATOMIC_SEQ_CST);

        __atomic_store_n(&Current->State, TaskState::Finishing, __ATOMIC_RELEASE);
    }

    while (true)
    {
        Engine->YieldCurrentTask();
    }
}

#ifndef PURE_SAFEPOINT_BUILD
//---------------------------------
// GCC/Clang function-entry instrumentation hook resolving WorkerControl -> OwnerEngine
extern "C" __attribute__((no_instrument_function))

//---------------------------------
// Executes __cyg_profile_func_enter routine
void __cyg_profile_func_enter(void* ThisFn, void* CallSite)
{
    (void)ThisFn;
    (void)CallSite;

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker != nullptr && Worker->OwnerEngine != nullptr)
    {
        Worker->OwnerEngine->PollPreemption(Worker);
    }
}

//---------------------------------
// GCC/Clang function-exit instrumentation hook
extern "C" __attribute__((no_instrument_function))

//---------------------------------
// Executes __cyg_profile_func_exit routine
void __cyg_profile_func_exit(void* ThisFn, void* CallSite)
{
    (void)ThisFn;
    (void)CallSite;
}
#endif

//---------------------------------
// Zero-syscall fast-path lookup of the calling worker's control block
WorkerControl* SchedulerEngine::GetCurrentWorkerFromTls()
{
#ifdef _WIN32
    uint32_t Slot =
        __atomic_load_n(&g_GlobalWorkerTlsSlot, __ATOMIC_ACQUIRE); // Process-wide Win32 TLS slot index storing WorkerControl pointer

    if (Slot == 0xFFFFFFFFU)
    {
        return nullptr;
    }

    WorkerControl* Worker = nullptr; // Pointer to the calling OS worker control block

    if (Slot < 64)
    {
        uint64_t Offset = 0x1480ULL + (static_cast<uint64_t>(Slot) * 8ULL); // Byte offset into Win64 TEB TLS slot array

        __asm__ __volatile__("movq %%gs:(%1), %0" : "=r"(Worker) : "r"(Offset) : "memory");
    }
    else
    {
        uint64_t ExpansionOffset = 0x1780ULL; // Byte offset (0x1780) to Win64 TEB TlsExpansionSlots pointer

        uint64_t* ExpansionSlots = nullptr; // Pointer to Win64 TEB secondary TLS expansion slot array

        __asm__ __volatile__("movq %%gs:(%1), %0" : "=r"(ExpansionSlots) : "r"(ExpansionOffset) : "memory");

        if (ExpansionSlots != nullptr)
        {
            Worker = reinterpret_cast<WorkerControl*>(ExpansionSlots[Slot - 64]);
        }
    }

    return Worker;
#else
    return t_LinuxWorkerControl;
#endif
}
