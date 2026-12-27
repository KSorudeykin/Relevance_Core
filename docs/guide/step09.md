# Step 09: Non-Blocking Channel Polling (`TrySend` & `TryReceive`)

## When to Use Non-Blocking Channel Operations
Sometimes a task should **never park** if a channel is full or empty—for example, when dropping stale sensor frames on a full telemetry queue, or draining a burst of queued items in one tight batch without context-switching between every item:

* **`TrySend(value)`:** Atomically claims a slot if space is available and returns `true`. If the ring buffer is full (or closed), it returns `false` immediately in a few nanoseconds without parking.
* **`TryReceive(&out)`:** Pops the next item if one is ready and returns `true`. If the ring buffer is empty, it returns `false` immediately without parking.

## Schematic
```mermaid
flowchart LR
    A["TrySend(1..6) into Capacity=4"] -->|"Slots 1..4 succeed"| B["4 items queued"]
    A -->|"Slots 5..6 return false"| C["Dropped without parking"]
    B -->|"while (TryReceive(&Val))"| D["Drained all 4 items in batch"]
```

## Code (`step09.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster              g_Cluster;
alignas(64) static TaskChannel<uint32_t, 4> g_Ring; // Holds at most 4 items
static TaskContext                          g_PollTask;
static uint32_t                             g_AcceptedCount = 0;
static uint32_t                             g_DrainedCount  = 0;

void NonBlockingPollTask(void*)
{
    // 1. Push 6 items into a 4-slot channel without blocking.
    //    The first 4 succeed; items 5 and 6 immediately return false.
    for (uint32_t Item = 1; Item <= 6; Item++)
    {
        if (g_Ring.TrySend(Item))
        {
            g_AcceptedCount++;
        }
    }

    // 2. Drain everything currently in the ring buffer in a single non-blocking loop.
    uint32_t Out = 0;
    while (g_Ring.TryReceive(&Out))
    {
        g_DrainedCount++;
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(1, 1000, 200);
    g_Ring.Initialize();

    g_PollTask.Initialize(1, 0, 0, &NonBlockingPollTask, nullptr, 32 * 1024);
    g_Cluster.SubmitTaskToNode(&g_PollTask);

    while (__atomic_load_n(&g_PollTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_PollTask.Destroy();

    Logger.WriteText("Step 09 OK: Accepted = ");
    Logger.WriteUInt64(g_AcceptedCount);
    Logger.WriteText(", Drained = ");
    Logger.WriteUInt64(g_DrainedCount);
    Logger.WriteText("\r\n");

    bool Ok = (g_AcceptedCount == 4U && g_DrainedCount == 4U);
    OsAPI::TerminateProcessImmediate(Ok ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step09.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step09.exe; .\step09.exe
```

## Expected Output
```text
Step 09 OK: Accepted = 4, Drained = 4
```

Previous: **[Step 08](step08.md)** | Next: **[Step 10: Multi-Channel Multiplexing (`ChannelSelect::WaitAny`)](step10.md)**

