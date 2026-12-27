// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "BenchmarkSuite.hpp"
#include "FaultTests.hpp"

extern "C" void __main();

static NumaCluster g_Cluster; // Primary multi-node NumaCluster instance orchestrating worker threads and tasks

#ifdef RELEASE_BENCHMARK

constexpr uint32_t kQuantumUs      = 1000; // Watchdog preemption quantum (1000 us) in Release benchmark builds
constexpr uint32_t kWatchdogPollUs = 200;  // Watchdog timer polling interval (200 us) in Release benchmark builds

#else

constexpr uint32_t kQuantumUs      = 500; // Watchdog preemption quantum (500 us) in Debug benchmark builds
constexpr uint32_t kWatchdogPollUs = 100; // Watchdog timer polling interval (100 us) in Debug benchmark builds

#endif

//---------------------------------
// Zero-CRT process entry point bootstrapping globals, logger, and cluster execution
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

#ifdef TEST_DOUBLE_FREE
    FaultTests::RunDoubleFreeTest(&Logger);
#endif

#if !defined(TEST_STACK_OVERFLOW) && !defined(TEST_HEAP_OVERFLOW)
#if defined(RELEASE_BENCHMARK) && defined(PURE_SAFEPOINT_BUILD)
    Logger.WriteText("=== Release (-O2, Zero-Prologue Pure Safepoint) Three-Phase Benchmark ===\r\n");
#elif defined(RELEASE_BENCHMARK)
    Logger.WriteText("=== Release (-O2, Instrumented) Three-Phase Benchmark: MPMC + Safepoints + Hot-Swap ===\r\n");
#else
    Logger.WriteText("=== Debug (-O0) Three-Phase Suite: MPMC + Safepoints + Discipline Hot-Swap ===\r\n");
#endif
#endif

    TriangularDiscipline TriangularPolicy; // Starvation-free triangular sweep scheduling policy instance

    g_Cluster.Initialize(4, &TriangularPolicy);

    constexpr uint32_t WorkersPerNode = 4; // Fixed worker thread count (4) spawned per NUMA node for benchmarks

    g_Cluster.StartAllNodes(WorkersPerNode, kQuantumUs, kWatchdogPollUs);

#ifdef TEST_STACK_OVERFLOW
    FaultTests::RunStackOverflowTest(&Logger, &g_Cluster);
#endif

#ifdef TEST_HEAP_OVERFLOW
    FaultTests::RunHeapOverflowTest(&Logger, &g_Cluster);
#endif

    ChannelPhaseMetrics Phase1 =
        BenchmarkSuite::RunChannelThroughputPhase(&g_Cluster); // Aggregated Phase 1 MPMC channel and Select throughput metrics

    PreemptPhaseMetrics Phase2 =
        BenchmarkSuite::RunCpuPreemptionPhase(&g_Cluster); // Aggregated Phase 2 safepoint preemption and exception metrics

    DisciplinePhaseMetrics Phase3 =
        BenchmarkSuite::RunDisciplineHotSwapPhase(&g_Cluster); // Aggregated Phase 3 live scheduling discipline hot-swap metrics

    g_Cluster.StopAllNodes();

    BenchmarkSuite::LogResults(&Logger, &g_Cluster, Phase1, Phase2, Phase3);

    Logger.WriteText("\r\n=== Verification Completed Cleanly ===\r\n");

    OsAPI::TerminateProcessImmediate(0);
}
