# Step 02: Booting `NumaCluster` & Running Your First Task

## Workers vs. Tasks
In this runtime, **OS threads are workers** and **your functions are lightweight tasks**:
1. **`NumaCluster`:** Discovers the physical NUMA nodes on your CPU and creates a `SchedulerEngine` per node. When you call `StartAllNodes(2, 1000, 200)`, it spawns 2 OS worker threads per node, pins each thread to a logical CPU core, and starts a high-resolution watchdog timer (`1000 µs` time slice, `200 µs` poll interval).
2. **`TaskContext`:** Represents a user-space task with its own NUMA-local stack (32 KB here) protected by a 16 KB hardware guard zone (`4 KB PAGE_NOACCESS` + `12 KB PAGE_GUARD`).
3. **Static 64-byte alignment (`alignas(64)`):** Large runtime structs (`g_Cluster`, `g_Task`) live in static BSS memory rather than on the stack, preventing bootstrap stack overflows and ensuring 64-byte cache-line alignment.
4. **Safe shutdown order:** Always call `g_Cluster.StopAllNodes()` *before* `g_Task.Destroy()` so you never free a task's stack while a worker thread is still running on it.

## Schematic
```mermaid
flowchart TD
    subgraph Main["OS Main Thread"]
        M1["Initialize & StartAllNodes()"] --> M2["SubmitTaskToNode(&g_Task)"]
        M2 --> M3["WaitOnAddress(&g_Task.State)"]
        M3 --> M4["StopAllNodes() & Destroy()"]
    end
    subgraph Worker["Worker Thread"]
        W1["DoubleValueTask(42)"] --> W2["State = Finished"]
    end
    M2 -.-> W1
    W2 -.-> M3
```

## Code (`step02.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_Task;
static volatile uint32_t       g_Result = 0;

// Every task entry function accepts a single `void*` argument and returns `void`.
void DoubleValueTask(void* Arg)
{
    uint32_t Value = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Arg));
    __atomic_store_n(&g_Result, Value * 2U, __ATOMIC_RELEASE);
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    // 1. Pick a scheduling policy and initialize 4 priority buckets (0 = highest).
    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);

    // 2. Spawn 2 OS worker threads per NUMA node.
    g_Cluster.StartAllNodes(2, 1000, 200);

    // 3. Initialize task (ID=1, Priority=0, Node=0, Entry, Arg=42, 32 KB stack) and submit.
    g_Task.Initialize(1, 0, 0, &DoubleValueTask, reinterpret_cast<void*>(42ULL), 32 * 1024);
    g_Cluster.SubmitTaskToNode(&g_Task);

    // 4. Park the OS main thread efficiently until the task transitions to Finished.
    while (__atomic_load_n(&g_Task.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        uint8_t Running = static_cast<uint8_t>(TaskState::Running);
        Win32Abi::WaitOnAddress(&g_Task.State, &Running, sizeof(uint8_t), 1);
    }

    // 5. Stop all worker threads before releasing task stack memory.
    g_Cluster.StopAllNodes();
    g_Task.Destroy();

    Logger.WriteText("Step 02 OK: Task computed = ");
    Logger.WriteUInt64(g_Result);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_Result == 84U) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step02.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step02.exe; .\step02.exe
```

## Expected Output
```text
Step 02 OK: Task computed = 84
```

Previous: **[Step 01](step01.md)** | Next: **[Step 03: Running Multiple Concurrent Tasks](step03.md)**
