// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

//---------------------------------
// Architectural Layer: Scheduling Discipline & Run Queue Unit Tests
// Purpose: Verifies PriorityQueueStorage bitmaps, Triangular/Strict/RoundRobin policies, work-stealing, and telemetry math.

#include "UnitTestHarness.hpp"
#include "TriangularQueue.hpp"

namespace
{
//---------------------------------
// No-op task entry routine used when testing TaskContext stack initialization
void DummyEntry(void*) {}
} // namespace

//---------------------------------
// Verifies PriorityQueueStorage O(1) FIFO push/pop and 64-bit ReadyBitmap tracking
void TestPriorityQueueStorageFifoAndBitmap(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    PriorityQueueStorage Storage; // O(1) 64-bit bitmap priority queue storage

    Storage.Reset(4);

    UT_EQ(Stats, Logger, Storage.ReadyBitmap, 0ULL);

    TaskContext T1 = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext T2 = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext T3 = {}; // User-space task control block and 16 KB guard-protected stack

    T1.TaskId   = 1;
    T1.Priority = 2;
    T2.TaskId   = 2;
    T2.Priority = 2;
    T3.TaskId   = 3;
    T3.Priority = 0;

    Storage.PushTail(&T1);
    Storage.PushTail(&T2);
    Storage.PushTail(&T3);

    UT_EQ(Stats, Logger, Storage.ReadyBitmap, (1ULL << 0) | (1ULL << 2));

    TaskContext* Pop1 = Storage.PopHead(2); // First task popped from priority bucket 2 FIFO queue
    TaskContext* Pop2 = Storage.PopHead(2); // Second task popped from priority bucket 2 FIFO queue

    UT_CHECK(Stats, Logger, Pop1 == &T1);
    UT_CHECK(Stats, Logger, Pop2 == &T2);

    UT_EQ(Stats, Logger, Storage.ReadyBitmap, (1ULL << 0));

    TaskContext* Pop3 = Storage.PopHead(0); // Task popped from priority bucket 0 FIFO queue

    UT_CHECK(Stats, Logger, Pop3 == &T3);

    UT_EQ(Stats, Logger, Storage.ReadyBitmap, 0ULL);
}


//---------------------------------
// Verifies TriangularDiscipline expanding prefix-sweep selection across priority buckets
void TestTriangularDisciplineSweep(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    PriorityQueueStorage Storage; // O(1) 64-bit bitmap priority queue storage

    Storage.Reset(4);

    Policy.OnActivate(&Storage);

    TaskContext P0A = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext P0B = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext P1A = {}; // User-space task control block and 16 KB guard-protected stack

    P0A.TaskId   = 10;
    P0A.Priority = 0;
    P0B.TaskId   = 11;
    P0B.Priority = 0;
    P1A.TaskId   = 20;
    P1A.Priority = 1;

    Policy.OnEnqueue(&Storage, &P0A);
    Policy.OnEnqueue(&Storage, &P0B);
    Policy.OnEnqueue(&Storage, &P1A);

    TaskContext* First  = Policy.SelectNext(&Storage, nullptr); // First task selected by TriangularDiscipline prefix sweep
    TaskContext* Second = Policy.SelectNext(&Storage, nullptr); // Second task selected by TriangularDiscipline prefix sweep
    TaskContext* Third  = Policy.SelectNext(&Storage, nullptr); // Third task selected by TriangularDiscipline prefix sweep

    UT_EQ(Stats, Logger, First->TaskId, 10ULL);
    UT_EQ(Stats, Logger, Second->TaskId, 11ULL);
    UT_EQ(Stats, Logger, Third->TaskId, 20ULL);
}


//---------------------------------
// Verifies StrictPriorityDiscipline highest-urgency preemption and running-task retention
void TestStrictPriorityDiscipline(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    StrictPriorityDiscipline Policy; // Active scheduling discipline policy instance

    PriorityQueueStorage Storage; // O(1) 64-bit bitmap priority queue storage

    Storage.Reset(4);

    Policy.OnActivate(&Storage);

    TaskContext Low  = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext High = {}; // User-space task control block and 16 KB guard-protected stack

    Low.TaskId    = 1;
    Low.Priority  = 3;
    Low.State     = TaskState::Running;
    High.TaskId   = 2;
    High.Priority = 1;

    Policy.OnEnqueue(&Storage, &High);

    TaskContext* Picked = Policy.SelectNext(&Storage, &Low); // Higher-priority task selected over lower-priority running task

    UT_EQ(Stats, Logger, Picked->TaskId, 2ULL);

    TaskContext Urgent = {}; // User-space task control block and 16 KB guard-protected stack

    Urgent.TaskId   = 3;
    Urgent.Priority = 0;
    Urgent.State    = TaskState::Running;

    Policy.OnEnqueue(&Storage, &Low);

    TaskContext* Kept = Policy.SelectNext(&Storage, &Urgent); // Retained highest-priority running TaskContext

    UT_EQ(Stats, Logger, Kept->TaskId, 3ULL);
}


//---------------------------------
// Verifies RoundRobinDiscipline equal-share rotation across active priority buckets
void TestRoundRobinDiscipline(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    RoundRobinDiscipline Policy; // Active scheduling discipline policy instance

    PriorityQueueStorage Storage; // O(1) 64-bit bitmap priority queue storage

    Storage.Reset(4);

    Policy.OnActivate(&Storage);

    TaskContext P0 = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext P1 = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext P2 = {}; // User-space task control block and 16 KB guard-protected stack

    P0.TaskId   = 100;
    P0.Priority = 0;
    P1.TaskId   = 101;
    P1.Priority = 1;
    P2.TaskId   = 102;
    P2.Priority = 2;

    Policy.OnEnqueue(&Storage, &P0);
    Policy.OnEnqueue(&Storage, &P1);
    Policy.OnEnqueue(&Storage, &P2);

    UT_EQ(Stats, Logger, Policy.SelectNext(&Storage, nullptr)->TaskId, 100ULL);
    UT_EQ(Stats, Logger, Policy.SelectNext(&Storage, nullptr)->TaskId, 101ULL);
    UT_EQ(Stats, Logger, Policy.SelectNext(&Storage, nullptr)->TaskId, 102ULL);
}


//---------------------------------
// Verifies TriangularRunQueue lock-free MPSC enqueue, FIFO drain, and non-blocking TrySteal
void TestRunQueueFifoAndTrySteal(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    TriangularRunQueue Queue; // Per-worker lock-free priority run queue

    Queue.Initialize(4, &Policy);

    TaskContext T1 = {}; // User-space task control block and 16 KB guard-protected stack
    TaskContext T2 = {}; // User-space task control block and 16 KB guard-protected stack

    T1.TaskId   = 1;
    T1.Priority = 0;
    T2.TaskId   = 2;
    T2.Priority = 0;

    Queue.Enqueue(&T1);
    Queue.Enqueue(&T2);

    UT_CHECK(Stats, Logger, Queue.HasPendingWork());

    TaskContext* Dequeued = Queue.DequeueNext(nullptr); // Oldest task drained in FIFO order by DequeueNext

    UT_EQ(Stats, Logger, Dequeued->TaskId, 1ULL);

    TaskContext* Stolen = Queue.TrySteal(); // Task acquired from victim queue via non-blocking TrySteal

    UT_EQ(Stats, Logger, Stolen->TaskId, 2ULL);

    UT_CHECK(Stats, Logger, !Queue.HasPendingWork());
}


//---------------------------------
// Verifies TaskContext guarded stack bounds and WorkerTelemetry min/max/avg cycle tracking
void TestTaskContextAndWorkerTelemetry(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TaskContext Task = {}; // Target user-space TaskContext instance

    Task.Initialize(55, 2, 0, &DummyEntry, nullptr, 16 * 1024);

    UT_EQ(Stats, Logger, Task.TaskId, 55ULL);

    UT_CHECK(Stats, Logger, Task.DeallocStack != 0);
    UT_CHECK(Stats, Logger, Task.StackLimit > Task.DeallocStack);
    UT_CHECK(Stats, Logger, Task.StackBase > Task.StackLimit);
    UT_CHECK(Stats, Logger, Task.Rsp > Task.StackLimit && Task.Rsp < Task.StackBase);

    Task.Destroy();

    WorkerTelemetry Tel = {}; // WorkerTelemetry struct verified for cycle and preempt accounting

    Tel.Reset();
    Tel.RecordSwitchCycles(100);
    Tel.RecordSwitchCycles(300);
    Tel.RecordStealCycles(250);
    Tel.RecordCooperativePreempt();
    Tel.RecordDeferredPreempt();

    UT_EQ(Stats, Logger, Tel.SwitchCount, 2ULL);
    UT_EQ(Stats, Logger, Tel.MinSwitchCycles, 100ULL);
    UT_EQ(Stats, Logger, Tel.MaxSwitchCycles, 300ULL);
    UT_EQ(Stats, Logger, Tel.TotalSwitchCycles, 400ULL);
    UT_EQ(Stats, Logger, Tel.StealCount, 1ULL);
    UT_EQ(Stats, Logger, Tel.CooperativePreemptCount, 1ULL);
    UT_EQ(Stats, Logger, Tel.DeferredPreemptCount, 1ULL);
}


//---------------------------------
// Registers and executes all 6 run-queue and scheduling discipline unit tests
void RegisterAndRunQueueAndPolicyTests(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    Logger->WriteText("[Suite 2: Queues & Scheduling Disciplines]\r\n");

    RunUnitTestCase(Stats, Logger, "07. PriorityQueueStorageFifoAndBitmap", &TestPriorityQueueStorageFifoAndBitmap);
    RunUnitTestCase(Stats, Logger, "08. TriangularDisciplineSweep", &TestTriangularDisciplineSweep);
    RunUnitTestCase(Stats, Logger, "09. StrictPriorityDiscipline", &TestStrictPriorityDiscipline);
    RunUnitTestCase(Stats, Logger, "10. RoundRobinDiscipline", &TestRoundRobinDiscipline);
    RunUnitTestCase(Stats, Logger, "11. RunQueueFifoAndTrySteal", &TestRunQueueFifoAndTrySteal);
    RunUnitTestCase(Stats, Logger, "12. TaskContextAndWorkerTelemetry", &TestTaskContextAndWorkerTelemetry);
}
