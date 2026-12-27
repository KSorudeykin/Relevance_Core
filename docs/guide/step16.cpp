// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_NumaTasks[4]; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_TasksCompleted = 0; // Atomic count of completed tasks in the guarded stack/heap tutorial

void NumaAwareJob(void*)
{
    volatile uint64_t Sum = 0; // Running accumulated sum

    for (uint64_t i = 0; i < 5000000ULL; i++) // Grid column or primary loop iteration index
    {
        Sum += i;

        if ((i & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Sum;
    __atomic_add_fetch(&g_TasksCompleted, 1U, __ATOMIC_RELEASE);
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 1000, 200);

    uint32_t NodeCount = g_Cluster.GetActiveNodeCount(); // Total count of Node items

    // Distribute 4 tasks evenly across all discovered NUMA nodes.
    // On single-node systems, PreferredNumaNode wraps safely modulo ActiveNodeCount.
    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        uint8_t TargetNode = static_cast<uint8_t>(Index % NodeCount); // Target physical NUMA node ID assigned to task

        g_NumaTasks[Index].Initialize(Index + 1U, 0, TargetNode, &NumaAwareJob, nullptr, 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_NumaTasks[Index]);
    }

    while (__atomic_load_n(&g_TasksCompleted, __ATOMIC_ACQUIRE) < 4U)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        g_NumaTasks[Index].Destroy();
    }

    Logger.WriteText("Step 16 OK: Active NUMA nodes = ");
    Logger.WriteUInt64(NodeCount);
    Logger.WriteText(", Tasks completed = ");
    Logger.WriteUInt64(g_TasksCompleted);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_TasksCompleted == 4U) ? 0U : 1U);
}
