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
// Architectural Layer: Phase 2 Safepoint Preemption & Cross-Core Exception Benchmark
// Purpose: Verifies cooperative preemption under CPU-bound loops alongside cross-core C++ exception rethrows.

#include "BenchmarkSuite.hpp"

namespace
{
#ifdef RELEASE_BENCHMARK

constexpr uint32_t kExceptionTasks = 8;            // Concurrent C++ exception migration tasks (8) in Release builds
constexpr uint32_t kTightLoopTasks = 16;           // Concurrent CPU-bound safepoint loop tasks (16) in Release builds
constexpr uint64_t kSpinIterations = 120000000ULL; // Safepoint-polled loop iterations per task (120M) in Release builds

#else

constexpr uint32_t kExceptionTasks = 4;           // Concurrent C++ exception migration tasks (4) in Debug builds
constexpr uint32_t kTightLoopTasks = 8;           // Concurrent CPU-bound safepoint loop tasks (8) in Debug builds
constexpr uint64_t kSpinIterations = 80000000ULL; // Safepoint-polled loop iterations per task (80M) in Debug builds

#endif

ExceptionTestPayload g_ExPayloads[kExceptionTasks]; // Argument payloads for Phase 2 cross-core C++ exception migration tasks

TaskContext g_ExTaskContexts[kExceptionTasks]; // TaskContext control blocks for Phase 2 C++ exception migration tasks

TightLoopPayload g_LoopPayloads[kTightLoopTasks]; // Argument payloads for Phase 2 CPU-bound safepoint loop tasks

TaskContext g_LoopTaskContexts[kTightLoopTasks]; // TaskContext control blocks for Phase 2 CPU-bound safepoint loop tasks

} // namespace

//---------------------------------
// Phase 2: CPU-bound cooperative safepoint preemption & cross-core C++ exception benchmark
PreemptPhaseMetrics BenchmarkSuite::RunCpuPreemptionPhase(NumaCluster* Cluster)
{
    PreemptPhaseMetrics Metrics = {}; // Aggregated Phase 2 exception and preemption metrics

    if (Cluster == nullptr)
    {
        return Metrics;
    }

    uint32_t          ActiveNodes         = Cluster->GetActiveNodeCount();     // Number of active populated NUMA nodes in the cluster
    volatile uint32_t ExceptionVerified   = 0;                                 // Atomic count of verified cross-core C++ exception rethrows
    volatile uint32_t TightLoopsCompleted = 0;                                 // Atomic count of completed CPU-bound safepoint spin loops
    uint64_t          StartUs             = OsAPI::GetMonotonicMicroseconds(); // Monotonic start timestamp in microseconds

    for (uint32_t Index = 0; Index < kExceptionTasks; Index++) // Zero-based loop iteration index
    {
        uint8_t NodeId = static_cast<uint8_t>(Index % ActiveNodes); // Target physical NUMA node ID assigned via modulo routing

        g_ExPayloads[Index].TaskId          = 300 + Index;
        g_ExPayloads[Index].VerifiedCounter = &ExceptionVerified;

        g_ExTaskContexts[Index].Initialize(300 + Index, 1, NodeId, &ExceptionMigrationRoutine, &g_ExPayloads[Index], 64 * 1024);

        Cluster->SubmitTaskToNode(&g_ExTaskContexts[Index]);
    }

    for (uint32_t Index = 0; Index < kTightLoopTasks; Index++) // Zero-based loop iteration index
    {
        uint8_t NodeId = static_cast<uint8_t>(Index % ActiveNodes); // Target physical NUMA node ID assigned via modulo routing

        g_LoopPayloads[Index].SpinIterations   = kSpinIterations;
        g_LoopPayloads[Index].CompletedCounter = &TightLoopsCompleted;

        g_LoopTaskContexts[Index].Initialize(400 + Index, 2, NodeId, &UninstrumentedTightLoopRoutine, &g_LoopPayloads[Index], 64 * 1024);

        Cluster->SubmitTaskToNode(&g_LoopTaskContexts[Index]);
    }

    while (true)
    {
        bool AllDone = true; // True once all participating tasks have finished

        for (uint32_t Index = 0; Index < kExceptionTasks; Index++) // Zero-based loop iteration index
        {
            if (__atomic_load_n(&g_ExTaskContexts[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
            {
                AllDone = false;
            }
        }

        for (uint32_t Index = 0; Index < kTightLoopTasks; Index++) // Zero-based loop iteration index
        {
            if (__atomic_load_n(&g_LoopTaskContexts[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
            {
                AllDone = false;
            }
        }

        if (AllDone)
        {
            break;
        }

        OsAPI::SleepMilliseconds(1);
    }

    uint64_t EndUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic completion timestamp in microseconds

    for (uint32_t Index = 0; Index < kExceptionTasks; Index++) // Zero-based loop iteration index
    {
        g_ExTaskContexts[Index].Destroy();
    }

    for (uint32_t Index = 0; Index < kTightLoopTasks; Index++) // Zero-based loop iteration index
    {
        g_LoopTaskContexts[Index].Destroy();
    }

    uint64_t ElapsedUs = (EndUs > StartUs) ? (EndUs - StartUs) : 1ULL; // Elapsed wall-clock duration in microseconds

    Metrics.ExpectedExceptions = kExceptionTasks;
    Metrics.VerifiedExceptions = ExceptionVerified;
    Metrics.ExpectedLoops      = kTightLoopTasks;
    Metrics.CompletedLoops     = TightLoopsCompleted;
    Metrics.WallTimeMs         = ElapsedUs / 1000ULL;

    return Metrics;
}


//---------------------------------
// Formats and prints Phase 1, Phase 2, Phase 3, and hardware RDTSC telemetry to stdout
void BenchmarkSuite::LogResults
(
    ConsoleLogger* Logger,               // Unbuffered Zero-CRT console output logger
    NumaCluster* Cluster,                // Target multi-node NumaCluster instance
    const ChannelPhaseMetrics& Phase1,   // Phase 1 MPMC channel and Select benchmark metrics
    const PreemptPhaseMetrics& Phase2,   // Phase 2 safepoint preemption and exception metrics
    const DisciplinePhaseMetrics& Phase3 // Phase 3 live discipline hot-swap benchmark metrics
)
{
    if (Logger == nullptr)
    {
        return;
    }

    Logger->WriteText("\r\n[Phase 1: Isolated Channel & Select Throughput]\r\n");
    Logger->WriteText("Control Commands Received (Expected ");
    Logger->WriteUInt64(Phase1.ExpectedControl);
    Logger->WriteText("): ");
    Logger->WriteUInt64(Phase1.TotalControlCommands);
    Logger->WriteText("\r\nData Packets Received (Expected ");
    Logger->WriteUInt64(Phase1.ExpectedPackets);
    Logger->WriteText("): ");
    Logger->WriteUInt64(Phase1.TotalDataMessages);
    Logger->WriteText("\r\nData Sequence Sum (Expected ");
    Logger->WriteUInt64(Phase1.ExpectedSum);
    Logger->WriteText("): ");
    Logger->WriteUInt64(Phase1.TotalDataSum);
    Logger->WriteText("\r\nPhase 1 Wall Time (ms): ");
    Logger->WriteUInt64(Phase1.WallTimeMs);
    Logger->WriteText("\r\nIsolated Channel Throughput (msgs/sec): ");
    Logger->WriteUInt64(Phase1.MsgsPerSec);
    Logger->WriteText("\r\n");

    Logger->WriteText("\r\n[Phase 2: CPU-Bound Safepoint Preemption & C++ Exceptions]\r\n");
    Logger->WriteText("Cross-Core Exceptions Verified (Expected ");
    Logger->WriteUInt64(Phase2.ExpectedExceptions);
    Logger->WriteText("): ");
    Logger->WriteUInt64(Phase2.VerifiedExceptions);
    Logger->WriteText("\r\nCooperative Safepoint Loops Completed (Expected ");
    Logger->WriteUInt64(Phase2.ExpectedLoops);
    Logger->WriteText("): ");
    Logger->WriteUInt64(Phase2.CompletedLoops);
    Logger->WriteText("\r\nPhase 2 Wall Time (ms): ");
    Logger->WriteUInt64(Phase2.WallTimeMs);
    Logger->WriteText("\r\n");

    Logger->WriteText("\r\n[Phase 3: Runtime Discipline Hot-Swapping (Strict -> RoundRobin -> Triangular)]\r\n");
    Logger->WriteText("Mixed-Priority Tasks Completed (Expected ");
    Logger->WriteUInt64(Phase3.ExpectedTasks);
    Logger->WriteText("): ");
    Logger->WriteUInt64(Phase3.CompletedTasks);
    Logger->WriteText("\r\nLive Discipline Policy Swaps Executed: ");
    Logger->WriteUInt64(Phase3.PolicySwapCount);
    Logger->WriteText("\r\nWork Units by Priority (P0 / P1 / P2 / P3): ");
    Logger->WriteUInt64(Phase3.PriorityWorkUnits[0]);
    Logger->WriteText(" / ");
    Logger->WriteUInt64(Phase3.PriorityWorkUnits[1]);
    Logger->WriteText(" / ");
    Logger->WriteUInt64(Phase3.PriorityWorkUnits[2]);
    Logger->WriteText(" / ");
    Logger->WriteUInt64(Phase3.PriorityWorkUnits[3]);
    Logger->WriteText("\r\nPhase 3 Wall Time (ms): ");
    Logger->WriteUInt64(Phase3.WallTimeMs);
    Logger->WriteText("\r\n");

    Logger->WriteClusterTelemetry(Cluster);
}
