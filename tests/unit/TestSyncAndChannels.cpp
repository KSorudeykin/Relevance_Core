// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

//---------------------------------
// Architectural Layer: CSP Channels, ChannelSelect, & TaskMutex Unit Tests
// Purpose: Verifies non-blocking/blocking TaskChannel operations, Close broadcasts, WaitAny multiplexing, and TaskMutex contention.

#include "UnitTestHarness.hpp"
#include "TaskChannel.hpp"

namespace
{
alignas(64) NumaCluster g_SyncCluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) TaskChannel<uint64_t, 4> g_ChanA; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskChannel<uint32_t, 4> g_ChanB; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskMutex g_TestMutex; // Cooperative atomic CAS mutex parking contended tasks without OS blocking

TaskContext g_SyncTasks[6]; // Reusable TaskContext array for Suite 4 CSP channel and mutex unit tests

//---------------------------------
// Sends 12 items through a 4-slot TaskChannel to exercise cooperative backpressure parking
void BlockingProducerRoutine(void*)
{
    for (uint64_t i = 1; i <= 12ULL; i++) // Grid column or primary loop iteration index
    {
        g_ChanA.Send(i);
    }

    g_ChanA.Close();
}

//---------------------------------
// Receives items from a TaskChannel until Close() and accumulates their sum
void BlockingConsumerRoutine(void* Arg)
{
    uint64_t* OutSum = static_cast<uint64_t*>(Arg); // Accumulated channel sum written to caller output pointer

    uint64_t Val = 0; // Dequeued scalar value
    uint64_t Sum = 0; // Running accumulated sum

    while (g_ChanA.Receive(&Val))
    {
        Sum += Val;
    }

    *OutSum = Sum; // Accumulated channel sum written to caller output pointer
}

//---------------------------------
// Blocks on a full TaskChannel::Send() and verifies false return when Close() is broadcast
void BlockedSenderUntilCloseRoutine(void* Arg)
{
    volatile uint32_t* FailedSends = static_cast<volatile uint32_t*>(Arg); // Output atomic counter tracking senders unblocked by Close()

    if (!g_ChanA.Send(999ULL))
    {
        __atomic_add_fetch(FailedSends, 1U, __ATOMIC_RELEASE);
    }
}

//---------------------------------
// Blocks on an empty TaskChannel::Receive() and verifies false return when Close() is broadcast
void BlockedReceiverUntilCloseRoutine(void* Arg)
{
    volatile uint32_t* FailedRecvs = static_cast<volatile uint32_t*>(Arg); // Output atomic counter tracking receivers unblocked by Close()

    uint64_t Val = 0; // Dequeued scalar value

    if (!g_ChanA.Receive(&Val))
    {
        __atomic_add_fetch(FailedRecvs, 1U, __ATOMIC_RELEASE);
    }
}

//---------------------------------
// Sleeps 2 ms and sends a token on Channel B to wake a task parked in ChannelSelect::WaitAny
void SelectSenderRoutine(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    Worker->OwnerEngine->TaskSleepUs(2000);

    g_ChanB.Send(42U);
}

//---------------------------------
// Waits across two heterogeneous channels via ChannelSelect::WaitAny and returns the winner
void SelectReceiverRoutine(void* Arg)
{
    int32_t* OutWinner = static_cast<int32_t*>(Arg); // Winning channel index written to caller output pointer

    IChannelSelectable* Watched[2] = {&g_ChanA, &g_ChanB}; // Array of selectable channel pointers passed to WaitAny

    *OutWinner = ChannelSelect::WaitAny(Watched, 2); // Winning channel index written to caller output pointer

    uint32_t Val = 0; // Dequeued scalar value

    g_ChanB.TryReceive(&Val);
}

//---------------------------------
// Performs 500 non-atomic read-modify-write increments protected by TaskMutex across 4 workers
void MutexWorkerRoutine(void* Arg)
{
    uint64_t* SharedCount = static_cast<uint64_t*>(Arg); // Total count of Shared items

    for (uint32_t i = 0; i < 500U; i++) // Grid column or primary loop iteration index
    {
        g_TestMutex.Lock();

        uint64_t Cur = *SharedCount; // Non-atomic snapshot of SharedCounter read inside TaskMutex

        SchedulerEngine::Safepoint();

        *SharedCount = Cur + 1ULL; // Total count of Shared items

        g_TestMutex.Unlock();
    }
}

//---------------------------------
// Polls TaskContext::State until the target task reaches TaskState::Finished
void WaitTaskFinished(TaskContext* T)
{
    while (__atomic_load_n(&T->State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }
}
} // namespace

//---------------------------------
// Verifies non-blocking TrySend/TryReceive capacity bounds, ring wrap-around, and Close()
void TestChannelTrySendReceiveWrapAndClose(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    g_ChanA.Initialize();

    uint64_t Out = 0; // 64-bit value dequeued by TryReceive during wrap-around verification

    UT_CHECK(Stats, Logger, !g_ChanA.TryReceive(&Out));

    for (uint64_t i = 1; i <= 4ULL; i++) // Grid column or primary loop iteration index
    {
        UT_CHECK(Stats, Logger, g_ChanA.TrySend(i * 10ULL));
    }

    UT_CHECK(Stats, Logger, !g_ChanA.TrySend(50ULL));

    for (uint64_t i = 1; i <= 4ULL; i++) // Grid column or primary loop iteration index
    {
        UT_CHECK(Stats, Logger, g_ChanA.TryReceive(&Out));

        UT_EQ(Stats, Logger, Out, i * 10ULL);
    }

    for (uint64_t Round = 1; Round <= 6ULL; Round++) // Current test or critical-section iteration round
    {
        UT_CHECK(Stats, Logger, g_ChanA.TrySend(Round));
        UT_CHECK(Stats, Logger, g_ChanA.TryReceive(&Out));

        UT_EQ(Stats, Logger, Out, Round);
    }

    g_ChanA.Close();

    UT_CHECK(Stats, Logger, !g_ChanA.TrySend(1ULL));
}


//---------------------------------
// Verifies cooperative sender/receiver parking when streaming more items than channel capacity
void TestChannelBlockingBackpressure(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SyncCluster.Initialize(4, &Policy);
    g_SyncCluster.StartAllNodes(2, 1000, 200);

    g_ChanA.Initialize();

    uint64_t Sum = 0; // Running accumulated sum

    g_SyncTasks[0].Initialize(1, 0, 0, &BlockingProducerRoutine, nullptr, 32 * 1024);
    g_SyncTasks[1].Initialize(2, 0, 0, &BlockingConsumerRoutine, &Sum, 32 * 1024);

    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[0]);
    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[1]);

    WaitTaskFinished(&g_SyncTasks[0]);
    WaitTaskFinished(&g_SyncTasks[1]);

    g_SyncCluster.StopAllNodes();

    g_SyncTasks[0].Destroy();
    g_SyncTasks[1].Destroy();

    UT_EQ(Stats, Logger, Sum, 78ULL);
}


//---------------------------------
// Verifies TaskChannel::Close() wakes all concurrently blocked senders and receivers
void TestChannelCloseBroadcastWakeup(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SyncCluster.Initialize(4, &Policy);
    g_SyncCluster.StartAllNodes(2, 1000, 200);

    g_ChanA.Initialize();

    for (uint64_t i = 0; i < 4ULL; i++) // Grid column or primary loop iteration index
    {
        g_ChanA.TrySend(i);
    }

    volatile uint32_t FailedSends = 0; // Count of blocked senders woken with false when Close() is called

    g_SyncTasks[0].Initialize(1, 0, 0, &BlockedSenderUntilCloseRoutine, const_cast<uint32_t*>(&FailedSends), 32 * 1024);
    g_SyncTasks[1].Initialize(2, 0, 0, &BlockedSenderUntilCloseRoutine, const_cast<uint32_t*>(&FailedSends), 32 * 1024);

    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[0]);
    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[1]);

    OsAPI::SleepMilliseconds(5);

    g_ChanA.Close();

    WaitTaskFinished(&g_SyncTasks[0]);
    WaitTaskFinished(&g_SyncTasks[1]);

    g_SyncTasks[0].Destroy();
    g_SyncTasks[1].Destroy();

    g_ChanA.Initialize();

    volatile uint32_t FailedRecvs = 0; // Count of blocked receivers woken with false when Close() is called

    g_SyncTasks[2].Initialize(3, 0, 0, &BlockedReceiverUntilCloseRoutine, const_cast<uint32_t*>(&FailedRecvs), 32 * 1024);
    g_SyncTasks[3].Initialize(4, 0, 0, &BlockedReceiverUntilCloseRoutine, const_cast<uint32_t*>(&FailedRecvs), 32 * 1024);

    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[2]);
    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[3]);

    OsAPI::SleepMilliseconds(5);

    g_ChanA.Close();

    WaitTaskFinished(&g_SyncTasks[2]);
    WaitTaskFinished(&g_SyncTasks[3]);

    g_SyncCluster.StopAllNodes();

    g_SyncTasks[2].Destroy();
    g_SyncTasks[3].Destroy();

    UT_EQ(Stats, Logger, FailedSends, 2ULL);
    UT_EQ(Stats, Logger, FailedRecvs, 2ULL);
}


//---------------------------------
// Verifies ChannelSelect::WaitAny multiplexes heterogeneous channels with zero heap allocation
void TestChannelSelectWaitAny(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SyncCluster.Initialize(4, &Policy);
    g_SyncCluster.StartAllNodes(2, 1000, 200);

    g_ChanA.Initialize();

    g_ChanB.Initialize();

    int32_t WinnerIndex = -1; // Winning channel index returned by ChannelSelect::WaitAny

    g_SyncTasks[0].Initialize(1, 0, 0, &SelectReceiverRoutine, &WinnerIndex, 32 * 1024);
    g_SyncTasks[1].Initialize(2, 0, 0, &SelectSenderRoutine, nullptr, 32 * 1024);

    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[0]);
    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[1]);

    WaitTaskFinished(&g_SyncTasks[0]);
    WaitTaskFinished(&g_SyncTasks[1]);

    g_SyncCluster.StopAllNodes();

    g_SyncTasks[0].Destroy();
    g_SyncTasks[1].Destroy();

    UT_EQ(Stats, Logger, static_cast<uint64_t>(WinnerIndex), 1ULL);
}


//---------------------------------
// Verifies ChannelSelect::WaitAny fast-paths immediately when a channel already holds data
void TestChannelSelectImmediateReady(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SyncCluster.Initialize(4, &Policy);
    g_SyncCluster.StartAllNodes(1, 1000, 200);

    g_ChanA.Initialize();

    g_ChanB.Initialize();

    g_ChanB.TrySend(7U);

    int32_t WinnerIndex = -1; // Winning channel index returned by ChannelSelect::WaitAny

    g_SyncTasks[0].Initialize(1, 0, 0, &SelectReceiverRoutine, &WinnerIndex, 32 * 1024);

    g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[0]);

    WaitTaskFinished(&g_SyncTasks[0]);

    g_SyncCluster.StopAllNodes();

    g_SyncTasks[0].Destroy();

    UT_EQ(Stats, Logger, static_cast<uint64_t>(WinnerIndex), 1ULL);
}


//---------------------------------
// Verifies TaskMutex mutual exclusion and cooperative FIFO waiter handoff under contention
void TestTaskMutexContention(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_SyncCluster.Initialize(4, &Policy);
    g_SyncCluster.StartAllNodes(4, 500, 100);

    g_TestMutex.Initialize();

    uint64_t SharedCounter = 0; // Shared 64-bit counter incremented 2000 times under TaskMutex

    for (uint32_t i = 0; i < 4; i++) // Grid column or primary loop iteration index
    {
        g_SyncTasks[i].Initialize(10U + i, 0, 0, &MutexWorkerRoutine, &SharedCounter, 32 * 1024);

        g_SyncCluster.SubmitTaskToNode(&g_SyncTasks[i]);
    }

    for (uint32_t i = 0; i < 4; i++) // Grid column or primary loop iteration index
    {
        WaitTaskFinished(&g_SyncTasks[i]);
    }

    g_SyncCluster.StopAllNodes();

    for (uint32_t i = 0; i < 4; i++) // Grid column or primary loop iteration index
    {
        g_SyncTasks[i].Destroy();
    }

    UT_EQ(Stats, Logger, SharedCounter, 2000ULL);
}


//---------------------------------
// Registers and executes all 6 CSP channel, ChannelSelect, and TaskMutex unit tests
void RegisterAndRunSyncAndChannelTests(UnitTestStats* Stats, ConsoleLogger* Logger)
{
    Logger->WriteText("[Suite 4: CSP Channels, ChannelSelect, & TaskMutex]\r\n");

    RunUnitTestCase(Stats, Logger, "19. ChannelTrySendReceiveWrapAndClose", &TestChannelTrySendReceiveWrapAndClose);
    RunUnitTestCase(Stats, Logger, "20. ChannelBlockingBackpressure", &TestChannelBlockingBackpressure);
    RunUnitTestCase(Stats, Logger, "21. ChannelCloseBroadcastWakeup", &TestChannelCloseBroadcastWakeup);
    RunUnitTestCase(Stats, Logger, "22. ChannelSelectWaitAny", &TestChannelSelectWaitAny);
    RunUnitTestCase(Stats, Logger, "23. ChannelSelectImmediateReady", &TestChannelSelectImmediateReady);
    RunUnitTestCase(Stats, Logger, "24. TaskMutexContention", &TestTaskMutexContention);
}
