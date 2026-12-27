// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

struct DomainError
{
    uint32_t Code; // Numeric error code carried by the custom C++ exception across cores
};

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_ExTask; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_CaughtCode = 0; // Exception error code verified after cross-core work-stealing and rethrow

void ExceptionMigrationTask(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    try
    {
        try
        {
            throw DomainError{777U};
        }
        catch (const DomainError& Err)
        {
            if (Worker != nullptr && Worker->OwnerEngine != nullptr)
            {
                Worker->OwnerEngine->TaskSleepUs(2000);
            }

            if (Err.Code == 777U)
            {
                throw;
            }
        }
    }
    catch (const DomainError& Rethrown)
    {
        __atomic_store_n(&g_CaughtCode, Rethrown.Code, __ATOMIC_RELEASE);
    }
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(4, 1000, 200);

    g_ExTask.Initialize(1, 0, 0, &ExceptionMigrationTask, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_ExTask);

    while (__atomic_load_n(&g_ExTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_ExTask.Destroy();

    Logger.WriteText("Step 11 OK: Cross-core rethrown exception code = ");
    Logger.WriteUInt64(g_CaughtCode);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_CaughtCode == 777U) ? 0U : 1U);
}
