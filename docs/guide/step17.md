# Step 17: Writing a Custom Scheduling Discipline (`ISchedulingDiscipline`)

## Plugging Your Own Scheduling Algorithm Into the Engine
You are not limited to the built-in `TriangularDiscipline`, `StrictPriorityDiscipline`, or `RoundRobinDiscipline`. You can implement any custom scheduling rule by subclassing **`ISchedulingDiscipline`** and overriding three methods:

1. **`OnActivate(PriorityQueueStorage* Storage)`:** Called once when your policy becomes active on a worker queue (use this to reset any internal cursors or weights).
2. **`OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task)`:** Called whenever a ready task arrives in the queue. Typically calls `Storage->PushTail(Task)` to append the task to its priority FIFO list in O(1).
3. **`SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask)`:** Called when a worker needs to pick the next task to run. `Storage->ReadyBitmap` is a 64-bit bitmask where bit `P` is `1` whenever priority bucket `P` has at least one waiting task (`__builtin_ctzll` finds the highest priority in a single CPU instruction, while `63 - __builtin_clzll` finds the lowest priority!).

In the example below, we write a **Reverse-Priority Discipline** that intentionally runs **lowest-priority (background) tasks first** before high-priority tasks.

## Schematic
```mermaid
flowchart LR
    Q["PriorityQueueStorage (ReadyBitmap)"] --> D["ReversePriorityDiscipline::SelectNext()"]
    D -->|"63 - __builtin_clzll(Bitmap)"| P3["Pops lowest priority bucket first!"]
```

## Code (`step17.cpp`)
```cpp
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

        bool     HasRunning  = (CurrentRunningTask != nullptr && CurrentRunningTask->State == TaskState::Running);
        uint32_t RunningPrio = HasRunning ? (CurrentRunningTask->Priority % Storage->NumPriorities) : 0;

        if (Storage->ReadyBitmap == 0)
        {
            return HasRunning ? CurrentRunningTask : nullptr;
        }

        // Find the highest set bit index (e.g., Priority 3 before Priority 0).
        uint32_t LowestUrgencyPrio = 63U - static_cast<uint32_t>(__builtin_clzll(Storage->ReadyBitmap));

        if (HasRunning && RunningPrio > LowestUrgencyPrio)
        {
            return CurrentRunningTask;
        }

        return Storage->PopHead(LowestUrgencyPrio);
    }
};

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_Tasks[2];
static volatile uint32_t       g_ExecutionOrder[2] = {};
static volatile uint32_t       g_OrderCursor       = 0;

void RecordOrderTask(void* Arg)
{
    uint32_t Tag = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Arg));
    uint32_t Pos = __atomic_fetch_add(&g_OrderCursor, 1U, __ATOMIC_SEQ_CST);
    if (Pos < 2U)
    {
        g_ExecutionOrder[Pos] = Tag;
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    ReversePriorityDiscipline CustomPolicy;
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
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step17.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step17.exe; .\step17.exe
```

## Expected Output
```text
Step 17 OK: Custom discipline ran task 300 before task 100
```

Previous: **[Step 16](step16.md)** | Next: **[Step 18: Hardware-Isolated Process Groups](step18.md)**

