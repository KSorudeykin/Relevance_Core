# Step 12: Live Scheduling Discipline Hot-Swapping

## Changing How Tasks Are Scheduled Without Stopping Workers
Different workloads need different scheduling rules—and sometimes your workload changes while the server is running. Because run-queue storage (`PriorityQueueStorage`) is separated from the selection algorithm (`ISchedulingDiscipline`), you can call **`g_Cluster.SetClusterDiscipline(&newPolicy)`** at any moment:

1. **`StrictPriorityDiscipline`:** Always runs the highest-priority task (`Priority 0` before `1`, `1` before `2`, etc.). Great for urgent latency spikes, though low-priority tasks wait while high-priority work is busy.
2. **`RoundRobinDiscipline`:** Rotates equally across every active priority bucket (`0 -> 1 -> 2 -> 3 -> 0`), giving every priority level an equal share of CPU time.
3. **`TriangularDiscipline`:** Uses an expanding prefix sweep (`[0]`, `[0..1]`, `[0..2]`, `[0..3]`), giving high-priority tasks extra turns while still guaranteeing starvation-free progress for lower-priority tasks.

When you call `SetClusterDiscipline()`, each worker atomically swaps its policy on its very next `DequeueNext()` without pausing threads or dropping queued tasks.

## Schematic
```mermaid
flowchart LR
    A["StrictPriorityDiscipline"] -->|"SetClusterDiscipline()"| B["RoundRobinDiscipline"]
    B -->|"SetClusterDiscipline()"| C["TriangularDiscipline"]
    C -->|"All 8 mixed-priority tasks finish"| D["Zero dropped tasks"]
```

## Code (`step12.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_Tasks[8];
static volatile uint32_t       g_CompletedTasks = 0;

void MixedPriorityWorker(void*)
{
    volatile uint64_t Acc = 0;

    for (uint64_t Step = 0; Step < 15000000ULL; Step++)
    {
        Acc++;
        if ((Step & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Acc;
    __atomic_add_fetch(&g_CompletedTasks, 1U, __ATOMIC_RELEASE);
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    StrictPriorityDiscipline StrictPolicy;
    RoundRobinDiscipline     RoundRobinPolicy;
    TriangularDiscipline     TriangularPolicy;

    ISchedulingDiscipline* Policies[3] = {
        &StrictPolicy,
        &RoundRobinPolicy,
        &TriangularPolicy
    };

    g_Cluster.Initialize(4, Policies[0]);
    g_Cluster.StartAllNodes(2, 500, 100);

    // Submit 8 tasks spread across Priorities 0, 1, 2, and 3.
    for (uint32_t Index = 0; Index < 8; Index++)
    {
        uint8_t Priority = static_cast<uint8_t>(Index % 4U);
        g_Tasks[Index].Initialize(Index + 1U, Priority, 0, &MixedPriorityWorker, nullptr, 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_Tasks[Index]);
    }

    // Hot-swap the cluster scheduling discipline every 5 ms while tasks are running!
    uint32_t SwapCount = 1;
    while (__atomic_load_n(&g_CompletedTasks, __ATOMIC_ACQUIRE) < 8U)
    {
        OsAPI::SleepMilliseconds(5);
        g_Cluster.SetClusterDiscipline(Policies[SwapCount % 3U]);
        SwapCount++;
    }

    g_Cluster.StopAllNodes();
    for (uint32_t Index = 0; Index < 8; Index++)
    {
        g_Tasks[Index].Destroy();
    }

    Logger.WriteText("Step 12 OK: Completed = ");
    Logger.WriteUInt64(g_CompletedTasks);
    Logger.WriteText(", Live policy swaps = ");
    Logger.WriteUInt64(SwapCount);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_CompletedTasks == 8U) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step12.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step12.exe; .\step12.exe
```

## Expected Output
```text
Step 12 OK: Completed = 8, Live policy swaps = 14
```

Previous: **[Step 11](step11.md)** | Next: **[Step 13: Hardware `RDTSC` Telemetry](step13.md)**
