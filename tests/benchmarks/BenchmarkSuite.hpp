// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#ifndef BENCHMARK_SUITE_HPP
#define BENCHMARK_SUITE_HPP

#include "ConsoleLogger.hpp"
#include "ChannelBenchmark.hpp"

// Aggregated throughput, packet count, and sequence sum metrics for Phase 1
struct ChannelPhaseMetrics
{
    uint64_t ExpectedControl;      // Expected number of control commands (heartbeats + shutdown tokens)
    uint64_t TotalControlCommands; // Actual number of control commands received across consumers
    uint64_t ExpectedPackets;      // Expected number of data packets emitted by all producers
    uint64_t TotalDataMessages;    // Actual number of data packets received across consumers
    uint64_t ExpectedSum;          // Expected mathematical sum verified at completion
    uint64_t TotalDataSum;         // Verified arithmetic sum of all received sequence numbers
    uint64_t WallTimeMs;           // Timeout or elapsed duration in milliseconds
    uint64_t MsgsPerSec;           // Measured ChannelSelect message throughput in messages per second
};

// Aggregated safepoint loop and cross-core exception counts for Phase 2
struct PreemptPhaseMetrics
{
    uint32_t ExpectedExceptions; // Expected number of cross-core C++ exception migration tasks
    uint32_t VerifiedExceptions; // Actual number of verified cross-core C++ exception rethrows
    uint32_t ExpectedLoops;      // Expected number of CPU-bound safepoint loop tasks
    uint32_t CompletedLoops;     // Actual number of completed CPU-bound safepoint loop tasks
    uint64_t WallTimeMs;         // Timeout or elapsed duration in milliseconds
};

// Aggregated policy swap and per-priority work-unit metrics for Phase 3
struct DisciplinePhaseMetrics
{
    uint32_t ExpectedTasks;        // Expected number of mixed-priority tasks in Phase 3
    uint32_t CompletedTasks;       // Actual number of completed mixed-priority tasks in Phase 3
    uint32_t PolicySwapCount;      // Number of live scheduling policy hot-swaps executed
    uint64_t PriorityWorkUnits[4]; // Completed work units recorded per priority bucket (0..3)
    uint64_t WallTimeMs;           // Timeout or elapsed duration in milliseconds
};

// Orchestrates the three-phase stress benchmark suite and prints RDTSC telemetry
class BenchmarkSuite
{
public:
    static ChannelPhaseMetrics RunChannelThroughputPhase(NumaCluster* Cluster);

    static PreemptPhaseMetrics RunCpuPreemptionPhase(NumaCluster* Cluster);

    static DisciplinePhaseMetrics RunDisciplineHotSwapPhase(NumaCluster* Cluster);

    static void LogResults
    (
        ConsoleLogger* Logger,               // Unbuffered Zero-CRT console output logger
        NumaCluster* Cluster,                // Target multi-node NumaCluster instance
        const ChannelPhaseMetrics& Phase1,   // Phase 1 MPMC channel and Select benchmark metrics
        const PreemptPhaseMetrics& Phase2,   // Phase 2 safepoint preemption and exception metrics
        const DisciplinePhaseMetrics& Phase3 // Phase 3 live discipline hot-swap benchmark metrics
    );
};

#endif
