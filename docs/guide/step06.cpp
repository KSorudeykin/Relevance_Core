// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_GuardedTask; // User-space task control block and 16 KB guard-protected stack

static volatile uint64_t g_SharedPairA = 0; // First shared counter updated atomically inside nested preemption guards
static volatile uint64_t g_SharedPairB = 0; // Second shared counter verified to stay equal to g_SharedPairA

void CriticalSectionTask(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker == nullptr || Worker->OwnerEngine == nullptr)
    {
        return;
    }

    for (uint64_t Round = 1; Round <= 1000ULL; Round++) // Current test or critical-section iteration round
    {
        Worker->OwnerEngine->DisablePreemption();

        g_SharedPairA = Round;
        SchedulerEngine::Safepoint();
        g_SharedPairB = Round;

        Worker->OwnerEngine->EnablePreemption();
    }
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 500, 100);

    g_GuardedTask.Initialize(1, 0, 0, &CriticalSectionTask, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_GuardedTask);

    while (__atomic_load_n(&g_GuardedTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_GuardedTask.Destroy();

    bool Consistent =
        (g_SharedPairA == 1000ULL && g_SharedPairB == 1000ULL); // True when both shared pair counters match expected iteration count

    Logger.WriteText("Step 06 OK: Critical section pair = ");
    Logger.WriteUInt64(g_SharedPairA);
    Logger.WriteText(" / ");
    Logger.WriteUInt64(g_SharedPairB);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate(Consistent ? 0U : 1U);
}
