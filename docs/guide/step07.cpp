// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskSync.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) static TaskMutex g_Mutex; // Cooperative atomic CAS mutex parking contended tasks without OS blocking

static TaskContext g_Workers[4]; // User-space task control block and 16 KB guard-protected stack

static uint64_t g_NonAtomicCounter = 0; // Non-atomic shared counter incremented inside TaskMutex critical sections

void ContendedCounterTask(void*)
{
    for (uint32_t i = 0; i < 1000; i++) // Grid column or primary loop iteration index
    {
        g_Mutex.Lock();

        uint64_t Temp = g_NonAtomicCounter; // Local snapshot of g_NonAtomicCounter read before yielding at Safepoint

        SchedulerEngine::Safepoint();
        g_NonAtomicCounter = Temp + 1ULL;

        g_Mutex.Unlock();
    }
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(4, 500, 100);

    g_Mutex.Initialize();

    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        g_Workers[Index].Initialize(Index + 1U, 0, 0, &ContendedCounterTask, nullptr, 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_Workers[Index]);
    }

    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        while (__atomic_load_n(&g_Workers[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }
    }

    g_Cluster.StopAllNodes();

    for (uint32_t Index = 0; Index < 4; Index++) // Zero-based loop iteration index
    {
        g_Workers[Index].Destroy();
    }

    Logger.WriteText("Step 07 OK: TaskMutex counter (Expected 4000) = ");
    Logger.WriteUInt64(g_NonAtomicCounter);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_NonAtomicCounter == 4000ULL) ? 0U : 1U);
}
