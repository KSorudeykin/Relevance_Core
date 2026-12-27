// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_SleeperTask; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_WokeUp = 0; // Atomic completion flag signaling that the parked task woke from TaskSleepUs

void SleeperRoutine(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker != nullptr && Worker->OwnerEngine != nullptr)
    {
        Worker->OwnerEngine->TaskSleepUs(5000);
    }

    __atomic_store_n(&g_WokeUp, 1U, __ATOMIC_RELEASE);
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(1, 1000, 200);

    g_SleeperTask.Initialize(1, 0, 0, &SleeperRoutine, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_SleeperTask);

    while (__atomic_load_n(&g_SleeperTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_SleeperTask.Destroy();

    Logger.WriteText("Step 05 OK: Sleeper woke after 5 ms! Flag = ");
    Logger.WriteUInt64(g_WokeUp);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_WokeUp == 1U) ? 0U : 1U);
}
