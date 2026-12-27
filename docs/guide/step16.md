# Step 16: Multi-Node NUMA Placement & Remote Work-Stealing

## Keeping Memory Local While Balancing Load Across Sockets
On multi-socket servers or high-core-count processors (such as AMD Threadripper / EPYC or multi-socket Xeon), memory is divided into **NUMA (Non-Uniform Memory Access) nodes**. Accessing RAM attached to a remote CPU socket is slower than accessing local RAM.

This framework is NUMA-aware out of the box:
1. **`g_Cluster.GetActiveNodeCount()`** reports how many populated NUMA nodes Windows detected on your machine (`1` on a typical desktop, `2+` on multi-node systems).
2. **`TaskContext::Initialize(..., NumaNode, ...)`** allocates the task's stack on that exact physical NUMA node via `VirtualAllocExNuma`, and `SubmitTaskToNode()` routes the task to that node's engine.
3. **Two-Tier Work-Stealing:** Idle workers first try to steal from peer workers on their **same NUMA node** (`TryStealFromLocalWorkers`) to preserve cache/memory locality. Only when the entire local node has no queued work do they steal from **remote NUMA nodes** (`TryStealFromRemoteNodes`).

## Schematic
```mermaid
flowchart TD
    subgraph Node0["NUMA Node 0"]
        N0W0["Worker 0"] <-->|"1. Local Steal (fast)"| N0W1["Worker 1"]
    end
    subgraph Node1["NUMA Node 1 (if present)"]
        N1W0["Worker 0"]
    end
    N0W0 <-.->|"2. Remote NUMA Steal (fallback)"| N1W0
```

## Code (`step16.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_NumaTasks[4];
static volatile uint32_t       g_TasksCompleted = 0;

void NumaAwareJob(void*)
{
    volatile uint64_t Sum = 0;
    for (uint64_t i = 0; i < 5000000ULL; i++)
    {
        Sum += i;
        if ((i & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }
    (void)Sum;
    __atomic_add_fetch(&g_TasksCompleted, 1U, __ATOMIC_RELEASE);
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 1000, 200);

    uint32_t NodeCount = g_Cluster.GetActiveNodeCount();

    // Distribute 4 tasks evenly across all discovered NUMA nodes.
    // On single-node systems, PreferredNumaNode wraps safely modulo ActiveNodeCount.
    for (uint32_t Index = 0; Index < 4; Index++)
    {
        uint8_t TargetNode = static_cast<uint8_t>(Index % NodeCount);
        g_NumaTasks[Index].Initialize(Index + 1U, 0, TargetNode, &NumaAwareJob, nullptr, 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_NumaTasks[Index]);
    }

    while (__atomic_load_n(&g_TasksCompleted, __ATOMIC_ACQUIRE) < 4U)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    for (uint32_t Index = 0; Index < 4; Index++)
    {
        g_NumaTasks[Index].Destroy();
    }

    Logger.WriteText("Step 16 OK: Active NUMA nodes = ");
    Logger.WriteUInt64(NodeCount);
    Logger.WriteText(", Tasks completed = ");
    Logger.WriteUInt64(g_TasksCompleted);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_TasksCompleted == 4U) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step16.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step16.exe; .\step16.exe
```

## Expected Output
```text
Step 16 OK: Active NUMA nodes = 1, Tasks completed = 4
```

Previous: **[Step 15](step15.md)** | Next: **[Step 17: Writing a Custom Scheduling Discipline (`ISchedulingDiscipline`)](step17.md)**
