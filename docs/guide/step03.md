# Step 03: Running Multiple Concurrent Tasks

## Parallel Execution Across Worker Cores
When you submit multiple tasks via `SubmitTaskToNode()`, the scheduler distributes them across the node's worker queues in round-robin order (`SubmitCursor`). If one worker finishes early while another still has queued tasks, the idle worker automatically steals work from its neighbor using lock-free `TrySteal()`.

Because multiple CPU cores execute your tasks simultaneously:
* Always use atomic operations (`__atomic_add_fetch`) when updating shared variables without a mutex.
* Give every concurrent task its own `TaskContext` instance (and its own stack).

## Schematic
```mermaid
flowchart LR
    Main["mainCRTStartup()"] --> T1["Task 1 (+10)"]
    Main --> T2["Task 2 (+20)"]
    Main --> T3["Task 3 (+30)"]
    Main --> T4["Task 4 (+40)"]
    T1 & T2 & T3 & T4 --> Sum["g_TotalSum = 100"]
```

## Code (`step03.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_Tasks[4];
static volatile uint64_t       g_TotalSum = 0;

void WorkerJob(void* Arg)
{
    uint64_t Amount = reinterpret_cast<uintptr_t>(Arg);

    // Atomic fetch-add guarantees thread-safe accumulation across all 4 cores.
    __atomic_add_fetch(&g_TotalSum, Amount, __ATOMIC_RELAXED);
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(4, 1000, 200);

    uint64_t Values[4] = { 10, 20, 30, 40 };

    // Initialize and launch 4 independent tasks in parallel.
    for (uint32_t Index = 0; Index < 4; Index++)
    {
        g_Tasks[Index].Initialize(Index + 1U, 0, 0, &WorkerJob, reinterpret_cast<void*>(Values[Index]), 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_Tasks[Index]);
    }

    // Wait until every task reaches TaskState::Finished.
    for (uint32_t Index = 0; Index < 4; Index++)
    {
        while (__atomic_load_n(&g_Tasks[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            uint8_t Running = static_cast<uint8_t>(TaskState::Running);
            Win32Abi::WaitOnAddress(&g_Tasks[Index].State, &Running, sizeof(uint8_t), 1);
        }
    }

    g_Cluster.StopAllNodes();
    for (uint32_t Index = 0; Index < 4; Index++)
    {
        g_Tasks[Index].Destroy();
    }

    Logger.WriteText("Step 03 OK: Sum of 4 tasks = ");
    Logger.WriteUInt64(g_TotalSum);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_TotalSum == 100ULL) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step03.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step03.exe; .\step03.exe
```

## Expected Output
```text
Step 03 OK: Sum of 4 tasks = 100
```

Previous: **[Step 02](step02.md)** | Next: **[Step 04: Cooperative Preemption (`Safepoint`)](step04.md)**
