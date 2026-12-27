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
// Architectural Layer: Core Scheduler Control Structures
// Purpose: Defines 64-byte cache-line-aligned TaskContext, WorkerControl, and cycle-accurate WorkerTelemetry blocks.

#ifndef TASK_AND_WORKER_HPP
#define TASK_AND_WORKER_HPP

#include "OsAPI.hpp"
#include "ExceptionABI.hpp"

class SchedulerEngine;    // Forward-declared per-NUMA-node scheduler engine
class TriangularRunQueue; // Forward-declared per-worker lock-free run queue

// Execution lifecycle states for user-space scheduled tasks
enum class TaskState : uint8_t
{
    Ready     = 0, // Queued and eligible to be selected by a worker
    Running   = 1, // Actively executing or runnable on a worker queue
    Blocked   = 2, // Parked on a channel, mutex, or sleep list
    Finished  = 3, // Completed execution and safe to destroy
    Finishing = 4  // Transitioning off-CPU during final yield
};

// Cycle-accurate per-worker switch, steal, and cooperative safepoint counters
struct WorkerTelemetry
{
    uint64_t SwitchCount;             // Total context switches completed on this worker
    uint64_t TotalSwitchCycles;       // Accumulated RDTSC cycles spent across all context switches
    uint64_t MinSwitchCycles;         // Minimum observed RDTSC cycles for a single context switch
    uint64_t MaxSwitchCycles;         // Maximum observed RDTSC cycles for a single context switch
    uint64_t StealCount;              // Total successful lock-free work-stealing operations performed
    uint64_t TotalStealCycles;        // Accumulated RDTSC cycles spent performing work-stealing
    uint64_t CooperativePreemptCount; // Count of cooperative yields triggered by quantum expiry or RequestWorkerPreempt
    uint64_t DeferredPreemptCount;    // Count of safepoints skipped due to PreemptDisabled or active stack unwinding

    void Reset();

    void RecordSwitchCycles(uint64_t ElapsedCycles);

    void RecordStealCycles(uint64_t ElapsedCycles);

    void RecordCooperativePreempt();

    void RecordDeferredPreempt();
};

// 64-byte cache-line-aligned user-space task control block, stack bounds, and exception state
class alignas(64) TaskContext
{
public:
    uint64_t                          Rsp;            // Saved x86-64 stack pointer for suspended user-space task
    uint64_t                          StackBase;      // Top virtual address of the task NUMA-allocated stack
    uint64_t                          StackLimit;     // Lower usable stack boundary immediately above the 16 KB guard zone
    uint64_t                          DeallocStack;   // Base allocation address passed to OsAPI::FreePages on task destruction
    ExceptionAbi::CxaExceptionGlobals ExceptionState; // Saved Itanium C++ ABI thread-local exception state migrating with the task
    TaskContext*                      Next;           // Intrusive singly-linked list pointer for run queues, sleep lists, and wait queues
    SchedulerEngine*                  LastEngine;     // Fallback SchedulerEngine pointer that last executed this task
    uint64_t                          WakeupTimeUs;   // Monotonic timestamp in microseconds when a sleeping task becomes runnable
    uint8_t                           Priority;       // Task urgency bucket index (0 = highest priority)
    uint8_t                           PreferredNumaNode; // Target physical NUMA node ID for stack allocation and initial submission
    TaskState                         State;             // Atomic execution lifecycle state (Ready, Running, Blocked, Finishing, Finished)
    volatile uint8_t                  OnCpu;          // Atomic flag indicating whether a worker thread is currently executing on this stack
    volatile uint8_t                  IsParking;      // Atomic flag indicating the task is transitioning off-CPU into a wait/sleep queue
    uint8_t                           ReservedPad[3]; // Explicit structure padding preserving 64-byte cache-line alignment
    uint32_t                          TaskId;         // Caller-assigned numeric identifier for diagnostics and debugging
    volatile uint32_t                 ParkEpoch;      // Monotonic epoch counter preventing stale or duplicate channel wakeups
    volatile int32_t                  PreemptDisabled; // Nested critical-section counter deferring cooperative safepoint preemptions

    void (*EntryFn)(void*); // Entry Fn component field

    void* EntryArg; // Opaque user argument pointer forwarded to EntryFn

    void Initialize(uint32_t Id, uint8_t TaskPriority, uint8_t NumaNode, void (*Function)(void*), void* Argument, size_t StackSize);

    void Destroy();
};

static_assert(alignof(TaskContext) >= 64, "TaskContext must maintain 64-byte alignment");

// 64-byte cache-line-aligned per-worker control block, run queue, and L1 preempt flag
class alignas(64) WorkerControl
{
public:
    volatile uint8_t    PreemptRequested;      // L1 cache-line flag set by watchdog or RequestWorkerPreempt to trigger yield
    volatile uint8_t    IsIdle;                // Atomic flag indicating this worker is parked in RunWorkerIdleLoop
    uint8_t             NumaNodeId;            // Physical NUMA node ID to which this OS worker thread is pinned
    volatile uint8_t    InContextSwitch;       // Guard flag preventing re-entrant preemption while swapping stacks
    volatile uint32_t   WakeSignal;            // 32-bit futex/WaitOnAddress word incremented to wake an idle worker
    uint32_t            WorkerIndex;           // Zero-based worker index within its parent SchedulerEngine
    SchedulerEngine*    OwnerEngine;           // Back-pointer to the SchedulerEngine owning this worker
    TriangularRunQueue* LocalQueue;            // Pointer to this worker private TriangularRunQueue
    TaskContext*        CurrentTask;           // Pointer to the TaskContext currently executing on this OS worker thread
    TaskContext*        PrevTaskToRequeue;     // Outgoing task pointer processed by FinishContextSwitch after stack swap
    TaskContext*        SleepInboxHead;        // Lock-free MPSC stack head for tasks entering TaskSleepUs
    TaskContext*        SleepListHead;         // Watchdog-owned singly-linked list of sleeping tasks ordered for wake polling
    TaskContext         IdleTask;              // Embedded idle TaskContext representing the worker OS idle loop
    volatile uint64_t   QuantumId;             // Monotonic counter incremented on every context-switch evaluation
    uint64_t            QuantumStartUs;        // Monotonic timestamp when the current task quantum began
    uint64_t            LastObservedQid;       // Last QuantumId observed by the watchdog to detect quantum overruns
    uint64_t            PendingSwitchStartTsc; // Start RDTSC timestamp captured before switch_context for latency measurement
    OsAPI::OsHandle     ThreadHandle;          // OS thread handle or pthread_t identifier for join on shutdown
    WorkerTelemetry     Telemetry;             // Cycle-accurate switch, steal, and safepoint counters for this worker

    void Initialize(uint32_t Index, uint8_t NodeId, SchedulerEngine* Engine, TriangularRunQueue* Queue);

    void RequestPreempt();

    bool ConsumePreempt();

    void SignalWake();
};

#endif
