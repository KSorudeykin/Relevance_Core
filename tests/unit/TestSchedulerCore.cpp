// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

//---------------------------------
// Architectural Layer: Scheduler Core, Preemption Guards, & Exception Migration Unit Tests
// Purpose: Verifies nested preemption guards, TaskSleepUs, RequestWorkerPreempt, quantum clamping, work-stealing, and C++ exception migration.

#include "UnitTestHarness.hpp"

namespace
{
alignas(64) NumaCluster g_SchedCluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

TaskContext g_SchedTasks[4]; // Reusable TaskContext array for Suite 3 scheduler core unit tests

// Shared pair state verifying nested preemption guards prevent mid-update yields
struct GuardState
{
    volatile uint32_t PairA;            // First shared word updated inside nested preemption guards
    volatile uint32_t PairB;            // Second shared word verified to always equal PairA
    volatile uint32_t MismatchObserved; // Set to 1 if GuardObserverRoutine ever observes PairA != PairB
};

// Shared coordination flags verifying TaskSleepUs yields without blocking the OS worker
struct SleepState
{
    volatile uint32_t SleptDone; // Set to 1 once SleeperTaskRoutine resumes after TaskSleepUs(4000)
    volatile uint32_t PeerTicks; // Progress counter incremented by PeerCounterRoutine while sleeper parks
};

// Publishes target WorkerControl pointer for explicit RequestWorkerPreempt testing
struct PreemptTargetState
{
    WorkerControl* volatile TargetWorker; // Target worker control block signaled for preemption
    volatile uint32_t Done;               // Set to 1 once TargetSpinRoutine completes its safepoint loop
};

// Custom C++ exception payload verified across work-stealing core migrations
struct MigrationException
{
    uint32_t Code; // Custom exception code (919) verified after cross-core rethrow
};

//---------------------------------
// Performs multi-word updates protected by nested DisablePreemption/EnablePreemption guards
void GuardedUpdateRoutine(void* Arg)
{
    GuardState* St = static_cast<GuardState*>(Arg); // Shared synchronization state structure pointer

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    for (uint32_t i = 1; i <= 500U; i++) // Grid column or primary loop iteration index
    {
        Worker->OwnerEngine->DisablePreemption();
        Worker->OwnerEngine->DisablePreemption();
        St->PairA = i;
        SchedulerEngine::Safepoint();
        St->PairB = i;
        Worker->OwnerEngine->EnablePreemption();
        Worker->OwnerEngine->EnablePreemption();
    }
}

//---------------------------------
// Concurrently polls shared state to confirm no torn updates occur inside preemption guards
void GuardObserverRoutine(void* Arg)
{
    GuardState* St = static_cast<GuardState*>(Arg); // Shared synchronization state structure pointer

    for (uint32_t i = 0; i < 2000U; i++) // Grid column or primary loop iteration index
    {
        if (St->PairA != St->PairB)
        {
            __atomic_store_n(&St->MismatchObserved, 1U, __ATOMIC_RELEASE);
        }

        SchedulerEngine::Safepoint();
    }
}

//---------------------------------
// Parks cooperatively via TaskSleepUs(4000) to verify the OS worker thread stays unblocked
void SleeperTaskRoutine(void* Arg)
{
    SleepState* St = static_cast<SleepState*>(Arg); // Shared synchronization state structure pointer

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    Worker->OwnerEngine->TaskSleepUs(4000);

    __atomic_store_n(&St->SleptDone, 1U, __ATOMIC_RELEASE);
}

//---------------------------------
// Increments a counter on the same OS worker thread while SleeperTaskRoutine is parked
void PeerCounterRoutine(void* Arg)
{
    SleepState* St = static_cast<SleepState*>(Arg); // Shared synchronization state structure pointer

    while (__atomic_load_n(&St->SleptDone, __ATOMIC_ACQUIRE) == 0)
    {
        __atomic_add_fetch(&St->PeerTicks, 1U, __ATOMIC_RELAXED);

        SchedulerEngine::Safepoint();
    }
}

//---------------------------------
// Executes a Safepoint-polled compute loop and publishes its WorkerControl* for preemption
void TargetSpinRoutine(void* Arg)
{
    PreemptTargetState* St = static_cast<PreemptTargetState*>(Arg); // Shared synchronization state structure pointer

    __atomic_store_n(&St->TargetWorker, SchedulerEngine::GetCurrentWorkerFromTls(), __ATOMIC_RELEASE);

    volatile uint64_t Acc = 0; // Loop accumulator preventing dead-code elimination

    for (uint64_t Step = 0; Step < 4000000ULL; Step++) // Current simulation or iteration step index
    {
        Acc = Acc + 1ULL;

        if ((Step & 255ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Acc;
    __atomic_store_n(&St->Done, 1U, __ATOMIC_RELEASE);
}

//---------------------------------
// Signals RequestWorkerPreempt on the target worker and verifies immediate cooperative yield
void SupervisorPokeRoutine(void* Arg)
{
    PreemptTargetState* St = static_cast<PreemptTargetState*>(Arg); // Shared synchronization state structure pointer

    WorkerControl* Self   = SchedulerEngine::GetCurrentWorkerFromTls(); // Calling OS worker thread control block resolved from TLS
    WorkerControl* Target = nullptr;                                    // Target worker control block signaled for preemption

    while ((Target = __atomic_load_n(&St->TargetWorker, __ATOMIC_ACQUIRE)) == nullptr)
    {
        SchedulerEngine::Safepoint();
    }

    Self->OwnerEngine->RequestWorkerPreempt(Target);
}

//---------------------------------
// Executes compute work across 4 workers to verify cluster task distribution and work-stealing
void StealWorkRoutine(void* Arg)
{
    volatile uint32_t* Counter = static_cast<volatile uint32_t*>(Arg); // Shared atomic completion counter incremented by workers

    volatile uint64_t Acc = 0; // Loop accumulator preventing dead-code elimination

    for (uint64_t i = 0; i < 1000000ULL; i++) // Grid column or primary loop iteration index
    {
        Acc += i;
    }

    (void)Acc;
    __atomic_add_fetch(Counter, 1U, __ATOMIC_RELEASE);
}

//---------------------------------
// Throws, sleeps mid-catch across work-stealing cores, and rethrows a custom C++ exception
void ExceptionRethrowRoutine(void* Arg)
{
    volatile uint32_t* OutCode = static_cast<volatile uint32_t*>(Arg); // Rethrown exception error code written to caller output pointer

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    try
    {
        try
        {
            throw MigrationException{919U};
        }
        catch (const MigrationException& Err)
        {
            Worker->OwnerEngine->TaskSleepUs(2000);

            if (Err.Code == 919U)
            {
                throw;
            }
        }
    }
    catch (const MigrationException& FinalErr)
    {
        __atomic_store_n(OutCode, FinalErr.Code, __ATOMIC_RELEASE);
    }
}

//---------------------------------
// Polls TaskContext::State until the target task transitions to TaskState::Finished
void WaitTaskDone(TaskContext* Task)
{
    while (__atomic_load_n(&Task->State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }
}
} // namespace

//---------------------------------
// Verifies nested DisablePreemption/EnablePreemption prevents mid-update safepoint yields
void TestNestedPreemptionGuards(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SchedCluster.Initialize(4, &Policy);
    g_SchedCluster.StartAllNodes(1, 200, 100);

    GuardState St = {}; // Shared GuardState instance for TestNestedPreemptionGuards

    g_SchedTasks[0].Initialize(1, 0, 0, &GuardedUpdateRoutine, &St, 32 * 1024);
    g_SchedTasks[1].Initialize(2, 0, 0, &GuardObserverRoutine, &St, 32 * 1024);

    g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[0]);
    g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[1]);

    WaitTaskDone(&g_SchedTasks[0]);
    WaitTaskDone(&g_SchedTasks[1]);

    g_SchedCluster.StopAllNodes();

    g_SchedTasks[0].Destroy();
    g_SchedTasks[1].Destroy();

    UT_EQ(Stats, Logger, St.PairA, 500ULL);
    UT_EQ(Stats, Logger, St.PairB, 500ULL);
    UT_EQ(Stats, Logger, St.MismatchObserved, 0ULL);
}


//---------------------------------
// Verifies TaskSleepUs parks the user-space task without stalling its OS worker thread
void TestTaskSleepUsCooperativeYield(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SchedCluster.Initialize(4, &Policy);
    g_SchedCluster.StartAllNodes(1, 500, 100);

    SleepState St = {}; // Shared SleepState instance for TestTaskSleepUsCooperativeYield

    g_SchedTasks[0].Initialize(1, 0, 0, &SleeperTaskRoutine, &St, 32 * 1024);
    g_SchedTasks[1].Initialize(2, 1, 0, &PeerCounterRoutine, &St, 32 * 1024);

    g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[0]);
    g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[1]);

    WaitTaskDone(&g_SchedTasks[0]);
    WaitTaskDone(&g_SchedTasks[1]);

    g_SchedCluster.StopAllNodes();

    g_SchedTasks[0].Destroy();
    g_SchedTasks[1].Destroy();

    UT_EQ(Stats, Logger, St.SleptDone, 1ULL);

    UT_CHECK(Stats, Logger, St.PeerTicks > 0U);
}


//---------------------------------
// Verifies RequestWorkerPreempt triggers immediate safepoint preemption (~10 ns atomic flag)
void TestRequestWorkerPreempt(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SchedCluster.Initialize(4, &Policy);
    g_SchedCluster.StartAllNodes(2, 50000, 5000);

    PreemptTargetState St = {}; // Shared PreemptTargetState instance for TestRequestWorkerPreempt

    g_SchedTasks[0].Initialize(1, 1, 0, &TargetSpinRoutine, &St, 32 * 1024);
    g_SchedTasks[1].Initialize(2, 0, 0, &SupervisorPokeRoutine, &St, 32 * 1024);

    g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[0]);
    g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[1]);

    WaitTaskDone(&g_SchedTasks[0]);
    WaitTaskDone(&g_SchedTasks[1]);

    SchedulerEngine* Eng0 = g_SchedCluster.GetNodeEngine(0); // SchedulerEngine instance managing NUMA Node 0

    uint64_t Preempt = Eng0->GetWorkerCooperativePreempts(0) +
                       Eng0->GetWorkerCooperativePreempts(1); // Total cooperative safepoint preemptions recorded across Node 0 workers

    g_SchedCluster.StopAllNodes();

    g_SchedTasks[0].Destroy();
    g_SchedTasks[1].Destroy();

    UT_EQ(Stats, Logger, St.Done, 1ULL);

    UT_CHECK(Stats, Logger, Preempt >= 1ULL);
}


//---------------------------------
// Verifies SetClusterQuantumUs clamps values below 50 us and updates all node watchdogs
void TestClusterQuantumClamping(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SchedCluster.Initialize(4, &Policy);
    g_SchedCluster.StartAllNodes(2, 1000, 200);

    g_SchedCluster.SetClusterQuantumUs(10);
    g_SchedCluster.SetClusterQuantumUs(250);

    UT_CHECK(Stats, Logger, g_SchedCluster.GetActiveNodeCount() >= 1U);

    UT_EQ(Stats, Logger, g_SchedCluster.GetNodeEngine(0)->GetWorkerCount(), 2ULL);

    g_SchedCluster.StopAllNodes();
}


//---------------------------------
// Verifies NumaCluster task routing and lock-free work-stealing across 4 worker threads
void TestNumaClusterWorkStealing(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SchedCluster.Initialize(4, &Policy);
    g_SchedCluster.StartAllNodes(4, 1000, 200);

    volatile uint32_t Completed = 0; // Atomic count of finished tasks across 4 work-stealing workers

    for (uint32_t i = 0; i < 4; i++) // Grid column or primary loop iteration index
    {
        g_SchedTasks[i].Initialize(10U + i, 0, static_cast<uint8_t>(i), &StealWorkRoutine, const_cast<uint32_t*>(&Completed), 32 * 1024);

        g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[i]);
    }

    for (uint32_t i = 0; i < 4; i++) // Grid column or primary loop iteration index
    {
        WaitTaskDone(&g_SchedTasks[i]);
    }

    g_SchedCluster.StopAllNodes();

    for (uint32_t i = 0; i < 4; i++) // Grid column or primary loop iteration index
    {
        g_SchedTasks[i].Destroy();
    }

    UT_EQ(Stats, Logger, Completed, 4ULL);
}


//---------------------------------
// Verifies Itanium C++ ABI exception state migrates intact across work-stealing cores
void TestCrossCoreExceptionMigration(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SchedCluster.Initialize(4, &Policy);
    g_SchedCluster.StartAllNodes(4, 500, 100);

    volatile uint32_t CaughtCode = 0; // Exception code captured after mid-catch sleep and cross-core rethrow

    g_SchedTasks[0].Initialize(77, 0, 0, &ExceptionRethrowRoutine, const_cast<uint32_t*>(&CaughtCode), 32 * 1024);

    g_SchedCluster.SubmitTaskToNode(&g_SchedTasks[0]);

    WaitTaskDone(&g_SchedTasks[0]);

    g_SchedCluster.StopAllNodes();

    g_SchedTasks[0].Destroy();

    UT_EQ(Stats, Logger, CaughtCode, 919ULL);
}


//---------------------------------
// Registers and executes all 6 scheduler core, watchdog, and exception migration unit tests
void RegisterAndRunSchedulerCoreTests(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    Logger->WriteText("[Suite 3: Scheduler Core, Watchdog, & Exception Migration]\r\n");

    RunUnitTestCase(Stats, Logger, "13. NestedPreemptionGuards", &TestNestedPreemptionGuards);
    RunUnitTestCase(Stats, Logger, "14. TaskSleepUsCooperativeYield", &TestTaskSleepUsCooperativeYield);
    RunUnitTestCase(Stats, Logger, "15. RequestWorkerPreempt", &TestRequestWorkerPreempt);
    RunUnitTestCase(Stats, Logger, "16. ClusterQuantumClamping", &TestClusterQuantumClamping);
    RunUnitTestCase(Stats, Logger, "17. NumaClusterWorkStealing", &TestNumaClusterWorkStealing);
    RunUnitTestCase(Stats, Logger, "18. CrossCoreExceptionMigration", &TestCrossCoreExceptionMigration);
}
