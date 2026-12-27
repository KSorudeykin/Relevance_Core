// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_LoopTasks[2]; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_Finished = 0; // Atomic flag confirming cooperative preemption via RequestWorkerPreempt

void ComputeLoop(void*)
{
    volatile uint64_t Acc = 0; // Loop accumulator preventing dead-code elimination

    for (uint64_t Step = 0; Step < 25000000ULL; Step++) // Current simulation or iteration step index
    {
        Acc++;

        if ((Step & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Acc;
    __atomic_add_fetch(&g_Finished, 1U, __ATOMIC_RELEASE);
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);

    // Start with a relaxed 2000 us (2 ms) quantum on 1 worker thread.
    g_Cluster.StartAllNodes(1, 2000, 100);

    for (uint32_t Index = 0; Index < 2; Index++) // Zero-based loop iteration index
    {
        g_LoopTasks[Index].Initialize(Index + 1U, 0, 0, &ComputeLoop, nullptr, 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_LoopTasks[Index]);
    }

    // Let tasks run briefly under the 2000 us quantum, then tighten to 100 us mid-flight.
    OsAPI::SleepMilliseconds(10);

    g_Cluster.SetClusterQuantumUs(100);

    while (__atomic_load_n(&g_Finished, __ATOMIC_ACQUIRE) < 2U)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_LoopTasks[0].Destroy();
    g_LoopTasks[1].Destroy();

    Logger.WriteText("Step 14 OK: Dynamically tightened quantum from 2000 us to 100 us!\r\n");
    Logger.WriteClusterTelemetry(&g_Cluster);

    OsAPI::TerminateProcessImmediate(0);
}
