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
// Architectural Layer: Phase 3 Live Scheduling Discipline Hot-Swap Benchmark
// Purpose: Hot-swaps StrictPriority, RoundRobin, and Triangular policies mid-flight across 16 mixed-priority tasks.

#include "BenchmarkSuite.hpp"

namespace
{
#ifdef RELEASE_BENCHMARK

constexpr uint32_t kTasksPerPriority = 4; // Tasks spawned per priority bucket (4 per level) in Release builds
constexpr uint32_t kPriorityBuckets  = 4; // Number of active priority buckets (0..3) in Release builds
constexpr uint32_t kTotalPrioTasks   = kTasksPerPriority * kPriorityBuckets; // Total mixed-priority tasks (16) in Release builds
constexpr uint64_t kPrioSpinSteps    = 60000000ULL; // Safepoint-polled spin iterations per task (60M) in Release builds
constexpr uint32_t kSwapIntervalMs   = 8;           // Timeout or elapsed duration in milliseconds

#else

constexpr uint32_t kTasksPerPriority = 4; // Tasks spawned per priority bucket (4 per level) in Debug builds
constexpr uint32_t kPriorityBuckets  = 4; // Number of active priority buckets (0..3) in Debug builds
constexpr uint32_t kTotalPrioTasks   = kTasksPerPriority * kPriorityBuckets; // Total mixed-priority tasks (16) in Debug builds
constexpr uint64_t kPrioSpinSteps    = 30000000ULL; // Safepoint-polled spin iterations per task (30M) in Debug builds
constexpr uint32_t kSwapIntervalMs   = 15;          // Timeout or elapsed duration in milliseconds

#endif

// Payload configuring priority level and work counters for live policy hot-swap tests
struct PriorityWorkerPayload
{
    uint8_t            PriorityLevel;    // Assigned priority bucket (0..3) for this benchmark worker
    uint64_t           SpinSteps;        // Total safepoint-polled loop iterations this worker executes
    volatile uint64_t* WorkUnitsCounter; // Pointer to per-priority atomic work-unit counter
    volatile uint32_t* CompletedCounter; // Pointer to shared atomic completed-task counter
};

PriorityWorkerPayload g_PrioPayloads[kTotalPrioTasks]; // Argument payloads for Phase 3 mixed-priority hot-swap benchmark tasks

TaskContext g_PrioTasks[kTotalPrioTasks]; // TaskContext control blocks for Phase 3 mixed-priority hot-swap tasks

//---------------------------------
// CPU-bound mixed-priority task exercising cooperative safepoints during policy swaps
__attribute__((no_instrument_function)) void MixedPrioritySpinRoutine(void* Argument)
{
    PriorityWorkerPayload* Payload = static_cast<PriorityWorkerPayload*>(Argument); // Typed benchmark worker configuration payload pointer

    if (Payload == nullptr)
    {
        return;
    }

    volatile uint64_t LocalAcc = 0; // Volatile loop accumulator preventing dead-code elimination

    for (uint64_t Step = 0; Step < Payload->SpinSteps; Step++) // Current simulation or iteration step index
    {
        LocalAcc = LocalAcc + 1ULL;

        if ((Step & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }

        if ((Step & 65535ULL) == 0 && Payload->WorkUnitsCounter != nullptr)
        {
            __atomic_add_fetch(Payload->WorkUnitsCounter, 1ULL, __ATOMIC_RELAXED);
        }
    }

    (void)LocalAcc;

    if (Payload->CompletedCounter != nullptr)
    {
        __atomic_add_fetch(Payload->CompletedCounter, 1U, __ATOMIC_RELAXED);
    }
}
} // namespace

//---------------------------------
// Phase 3: Hot-swaps StrictPriority, RoundRobin, & Triangular disciplines mid-flight
DisciplinePhaseMetrics BenchmarkSuite::RunDisciplineHotSwapPhase(NumaCluster* Cluster)
{
    DisciplinePhaseMetrics Metrics = {}; // Aggregated Phase 3 hot-swap and per-priority work metrics

    if (Cluster == nullptr)
    {
        return Metrics;
    }

    StrictPriorityDiscipline StrictPolicy; // Strict fixed-priority scheduling policy instance

    RoundRobinDiscipline RoundRobinPolicy; // Equal-share round-robin scheduling policy instance

    TriangularDiscipline TriangularPolicy; // Starvation-free triangular sweep scheduling policy instance

    ISchedulingDiscipline* Policies[3] = {// Array of scheduling policies rotated during live hot-swap
                                          &StrictPolicy, &RoundRobinPolicy, &TriangularPolicy};

    uint32_t          ActiveNodes                 = Cluster->GetActiveNodeCount(); // Number of active populated NUMA nodes in the cluster
    volatile uint64_t WorkUnits[kPriorityBuckets] = {}; // Per-priority atomic counters tracking completed work units
    volatile uint32_t CompletedTasks              = 0;  // Atomic count of finished mixed-priority tasks
    uint64_t          StartUs                     = OsAPI::GetMonotonicMicroseconds(); // Monotonic start timestamp in microseconds

    Cluster->SetClusterDiscipline(Policies[0]);

    for (uint32_t Index = 0; Index < kTotalPrioTasks; Index++) // Zero-based loop iteration index
    {
        uint8_t Priority = static_cast<uint8_t>(Index % kPriorityBuckets); // Assigned task priority bucket index (0..3)

        uint8_t NodeId =
            static_cast<uint8_t>((Index / kPriorityBuckets) % ActiveNodes); // Target physical NUMA node ID assigned via modulo routing

        g_PrioPayloads[Index].PriorityLevel    = Priority;
        g_PrioPayloads[Index].SpinSteps        = kPrioSpinSteps;
        g_PrioPayloads[Index].WorkUnitsCounter = &WorkUnits[Priority];
        g_PrioPayloads[Index].CompletedCounter = &CompletedTasks;

        g_PrioTasks[Index].Initialize(500 + Index, Priority, NodeId, &MixedPrioritySpinRoutine, &g_PrioPayloads[Index], 64 * 1024);

        Cluster->SubmitTaskToNode(&g_PrioTasks[Index]);
    }

    uint32_t SwapCount = 1; // Count of live scheduling discipline swaps performed during Phase 3

    while (true)
    {
        bool AllDone = true; // True once all participating tasks have finished

        for (uint32_t Index = 0; Index < kTotalPrioTasks; Index++) // Zero-based loop iteration index
        {
            if (__atomic_load_n(&g_PrioTasks[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
            {
                AllDone = false;
            }
        }

        if (AllDone)
        {
            break;
        }

        OsAPI::SleepMilliseconds(kSwapIntervalMs);

        ISchedulingDiscipline* NextPolicy = Policies[SwapCount % 3U]; // Next scheduling policy staged for cluster-wide hot-swap

        Cluster->SetClusterDiscipline(NextPolicy);
        SwapCount++;
    }

    Cluster->SetClusterDiscipline(&TriangularPolicy);

    uint64_t EndUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic completion timestamp in microseconds

    for (uint32_t Index = 0; Index < kTotalPrioTasks; Index++) // Zero-based loop iteration index
    {
        g_PrioTasks[Index].Destroy();
    }

    uint64_t ElapsedUs = (EndUs > StartUs) ? (EndUs - StartUs) : 1ULL; // Elapsed wall-clock duration in microseconds

    Metrics.ExpectedTasks   = kTotalPrioTasks;
    Metrics.CompletedTasks  = CompletedTasks;
    Metrics.PolicySwapCount = SwapCount;
    Metrics.WallTimeMs      = ElapsedUs / 1000ULL;

    for (uint32_t Prio = 0; Prio < kPriorityBuckets; Prio++) // Priority bucket index (0..3) copied into final phase metrics
    {
        Metrics.PriorityWorkUnits[Prio] = WorkUnits[Prio];
    }

    return Metrics;
}
