// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_Tasks[4]; // User-space task control block and 16 KB guard-protected stack

static volatile uint64_t g_TotalSum = 0; // Atomic accumulator summing payloads across all 4 worker tasks

void WorkerJob(void* Arg)
{
    uint64_t Amount = reinterpret_cast<uintptr_t>(Arg); // Numeric summand unpacked from void* task parameter

    __atomic_add_fetch(&g_TotalSum, Amount, __ATOMIC_RELAXED);
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(4, 1000, 200);

    uint64_t Values[4] = {10, 20, 30, 40}; // Input payload array {10, 20, 30, 40} passed to the 4 worker tasks

    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        g_Tasks[Index].Initialize(Index + 1U, 0, 0, &WorkerJob, reinterpret_cast<void*>(Values[Index]), 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_Tasks[Index]);
    }

    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        while (__atomic_load_n(&g_Tasks[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }
    }

    g_Cluster.StopAllNodes();

    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        g_Tasks[Index].Destroy();
    }

    Logger.WriteText("Step 03 OK: Sum of 4 tasks = ");
    Logger.WriteUInt64(g_TotalSum);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_TotalSum == 100ULL) ? 0U : 1U);
}
