// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_LoopTasks[2]; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_Finished = 0; // Atomic flag set once the consumer drains all messages from the channel

void CpuSpinTask(void*)
{
    volatile uint64_t Acc = 0; // Loop accumulator preventing dead-code elimination

    for (uint64_t Step = 0; Step < 20000000ULL; Step++) // Current simulation or iteration step index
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
    g_Cluster.StartAllNodes(1, 500, 100);

    for (uint32_t Index = 0; Index < 2; Index++) // Zero-based loop iteration index
    {
        g_LoopTasks[Index].Initialize(Index + 1U, 0, 0, &CpuSpinTask, nullptr, 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_LoopTasks[Index]);
    }

    while (__atomic_load_n(&g_Finished, __ATOMIC_ACQUIRE) < 2U)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_LoopTasks[0].Destroy();
    g_LoopTasks[1].Destroy();

    Logger.WriteText("Step 04 OK: 2 CPU loops shared 1 worker! Completed = ");
    Logger.WriteUInt64(g_Finished);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate(0);
}
