// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_Tasks[8]; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_CompletedTasks = 0; // Atomic count of finished tasks across the live policy hot-swap tutorial

void MixedPriorityWorker(void*)
{
    volatile uint64_t Acc = 0; // Loop accumulator preventing dead-code elimination

    for (uint64_t Step = 0; Step < 15000000ULL; Step++) // Current simulation or iteration step index
    {
        Acc++;

        if ((Step & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Acc;
    __atomic_add_fetch(&g_CompletedTasks, 1U, __ATOMIC_RELEASE);
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    StrictPriorityDiscipline StrictPolicy; // Strict fixed-priority scheduling policy instance

    RoundRobinDiscipline RoundRobinPolicy; // Equal-share round-robin scheduling policy instance

    TriangularDiscipline TriangularPolicy; // Starvation-free triangular sweep scheduling policy instance

    ISchedulingDiscipline* Policies[3] = {// Array of scheduling policies rotated during live hot-swap
                                          &StrictPolicy, &RoundRobinPolicy, &TriangularPolicy};

    g_Cluster.Initialize(4, Policies[0]);
    g_Cluster.StartAllNodes(2, 500, 100);

    for (uint32_t Index = 0; Index < 8; Index++) // Zero-based loop iteration index
    {
        uint8_t Priority = static_cast<uint8_t>(Index % 4U); // Assigned task priority bucket index (0..3)

        g_Tasks[Index].Initialize(Index + 1U, Priority, 0, &MixedPriorityWorker, nullptr, 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_Tasks[Index]);
    }

    uint32_t SwapCount = 1; // Number of live scheduling discipline hot-swaps executed during the run

    while (__atomic_load_n(&g_CompletedTasks, __ATOMIC_ACQUIRE) < 8U)
    {
        OsAPI::SleepMilliseconds(5);

        g_Cluster.SetClusterDiscipline(Policies[SwapCount % 3U]);
        SwapCount++;
    }

    g_Cluster.StopAllNodes();

    for (uint32_t Index = 0; Index < 8; Index++) // Zero-based loop iteration index
    {
        g_Tasks[Index].Destroy();
    }

    Logger.WriteText("Step 12 OK: Completed = ");
    Logger.WriteUInt64(g_CompletedTasks);
    Logger.WriteText(", Live policy swaps = ");
    Logger.WriteUInt64(SwapCount);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_CompletedTasks == 8U) ? 0U : 1U);
}
