// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

// Custom scheduling discipline: always picks the HIGHEST priority index (lowest urgency) first.
class ReversePriorityDiscipline : public ISchedulingDiscipline
{
public:
    virtual void OnActivate(PriorityQueueStorage* Storage) override
    {
        (void)Storage;
    }

    virtual void OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task) override
    {
        if (Storage != nullptr && Task != nullptr)
        {
            Storage->PushTail(Task);
        }
    }

    virtual TaskContext* SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask) override
    {
        if (Storage == nullptr)
        {
            return nullptr;
        }

        bool HasRunning =
            (CurrentRunningTask != nullptr &&
             CurrentRunningTask->State == TaskState::Running); // True when CurrentRunningTask is actively in TaskState::Running

        uint32_t RunningPrio = HasRunning ? (CurrentRunningTask->Priority % Storage->NumPriorities)
                                          : 0; // Normalized priority bucket of CurrentRunningTask in custom SelectNext

        if (Storage->ReadyBitmap == 0)
        {
            return HasRunning ? CurrentRunningTask : nullptr;
        }

        // Find the highest set bit index (e.g., Priority 3 before Priority 0).
        uint32_t LowestUrgencyPrio =
            63U -
            static_cast<uint32_t>(__builtin_clzll(Storage->ReadyBitmap)); // Highest-numbered priority index extracted via __builtin_clzll

        if (HasRunning && RunningPrio > LowestUrgencyPrio)
        {
            return CurrentRunningTask;
        }

        return Storage->PopHead(LowestUrgencyPrio);
    }
};

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_Tasks[2]; // User-space task control block and 16 KB guard-protected stack

static volatile uint32_t g_ExecutionOrder[2] = {}; // Recorded task ID execution sequence verifying custom policy ordering
static volatile uint32_t g_OrderCursor       = 0;  // Atomic write cursor into g_ExecutionOrder

void RecordOrderTask(void* Arg)
{
    uint32_t Tag = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Arg));  // Numeric task tag recorded in execution order array
    uint32_t Pos = __atomic_fetch_add(&g_OrderCursor, 1U, __ATOMIC_SEQ_CST); // Atomic write cursor index into execution order array

    if (Pos < 2U)
    {
        g_ExecutionOrder[Pos] = Tag;
    }
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    ReversePriorityDiscipline CustomPolicy; // User-defined custom scheduling discipline instance

    g_Cluster.Initialize(4, &CustomPolicy);

    // 1 worker thread ensures deterministic ordering from the queue.
    g_Cluster.StartAllNodes(1, 1000, 200);

    // Task 1 has Priority 0 (urgent), Task 2 has Priority 3 (background).
    // ReversePriorityDiscipline will run Task 2 (Priority 3) FIRST!
    g_Tasks[0].Initialize(1, 0, 0, &RecordOrderTask, reinterpret_cast<void*>(100ULL), 32 * 1024);
    g_Tasks[1].Initialize(2, 3, 0, &RecordOrderTask, reinterpret_cast<void*>(300ULL), 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_Tasks[0]);
    g_Cluster.SubmitTaskToNode(&g_Tasks[1]);

    while (__atomic_load_n(&g_OrderCursor, __ATOMIC_ACQUIRE) < 2U)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_Tasks[0].Destroy();
    g_Tasks[1].Destroy();

    Logger.WriteText("Step 17 OK: Custom discipline ran task ");
    Logger.WriteUInt64(g_ExecutionOrder[0]);
    Logger.WriteText(" before task ");
    Logger.WriteUInt64(g_ExecutionOrder[1]);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_ExecutionOrder[0] == 300U) ? 0U : 1U);
}
