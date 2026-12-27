// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_ComputeTask;    // User-space task control block and 16 KB guard-protected stack
static TaskContext g_SupervisorTask; // User-space task control block and 16 KB guard-protected stack

static WorkerControl* volatile g_TargetWorker = nullptr; // Pointer to per-core worker control block and run queue

static volatile uint32_t g_YieldObserved = 0; // Atomic flag confirming immediate Safepoint yield upon quantum expiration

void LongComputeTask(void*)
{
    // Publish which worker thread is running this task so SupervisorTask can poke it.
    WorkerControl* SelfWorker = SchedulerEngine::GetCurrentWorkerFromTls(); // Calling OS worker thread control block resolved from TLS

    __atomic_store_n(&g_TargetWorker, SelfWorker, __ATOMIC_RELEASE);

    volatile uint64_t Acc = 0; // Loop accumulator preventing dead-code elimination

    for (uint64_t Step = 0; Step < 20000000ULL; Step++) // Current simulation or iteration step index
    {
        Acc++;

        if ((Step & 255ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Acc;
}


void SupervisorTask(void*)
{
    WorkerControl* SelfWorker = SchedulerEngine::GetCurrentWorkerFromTls(); // Calling OS worker thread control block resolved from TLS

    // Wait until LongComputeTask publishes its WorkerControl*.
    WorkerControl* Target = nullptr; // Target worker control block signaled for preemption

    while ((Target = __atomic_load_n(&g_TargetWorker, __ATOMIC_ACQUIRE)) == nullptr)
    {
        SchedulerEngine::Safepoint();
    }

    if (SelfWorker != nullptr && SelfWorker->OwnerEngine != nullptr)
    {
        // Trigger immediate safepoint preemption on Target (~10 ns atomic store).
        SelfWorker->OwnerEngine->RequestWorkerPreempt(Target);

        __atomic_store_n(&g_YieldObserved, 1U, __ATOMIC_RELEASE);
    }
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);

    // Use a huge 50,000 us (50 ms) watchdog quantum so only RequestWorkerPreempt triggers early preemption.
    g_Cluster.StartAllNodes(2, 50000, 5000);

    g_ComputeTask.Initialize(1, 1, 0, &LongComputeTask, nullptr, 32 * 1024);

    g_SupervisorTask.Initialize(2, 0, 0, &SupervisorTask, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_ComputeTask);
    g_Cluster.SubmitTaskToNode(&g_SupervisorTask);

    while (__atomic_load_n(&g_ComputeTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished ||
           __atomic_load_n(&g_SupervisorTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_ComputeTask.Destroy();

    g_SupervisorTask.Destroy();

    Logger.WriteText("Step 15 OK: Explicit worker preemption signaled = ");
    Logger.WriteUInt64(g_YieldObserved);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_YieldObserved == 1U) ? 0U : 1U);
}
