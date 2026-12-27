# Step 06: Critical Sections & Preemption Guards

## Why Preemption Guards Exist
Suppose a task is halfway through updating a multi-field structure or hardware buffer, and its loop hits a `SchedulerEngine::Safepoint()`. If the watchdog's time slice just expired, the task would be swapped out mid-update, leaving another task to read half-written data.

To prevent that without OS locks, call **`Engine->DisablePreemption()`** before your critical update and **`Engine->EnablePreemption()`** afterward:
1. `DisablePreemption()` increments a counter (`TaskContext::PreemptDisabled`) stored directly inside your task's control block—so even if your task later migrates across cores, its guard count travels with it.
2. While `PreemptDisabled > 0`, any `Safepoint()` call sees the guard, increments `DeferredPreemptCount` in telemetry, and **refuses to switch out**.
3. The moment `EnablePreemption()` brings the counter back to `0`, it immediately checks if a preemption was deferred and yields cleanly if needed.

## Schematic
```mermaid
flowchart LR
    A["DisablePreemption()"] --> B["Safepoint() called (Preempt Deferred!)"]
    B --> C["Finish multi-word update"]
    C --> D["EnablePreemption() -> Yields immediately if deferred"]
```

## Code (`step06.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_GuardedTask;
static volatile uint64_t       g_SharedPairA = 0;
static volatile uint64_t       g_SharedPairB = 0;

void CriticalSectionTask(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls();
    if (Worker == nullptr || Worker->OwnerEngine == nullptr)
    {
        return;
    }

    for (uint64_t Round = 1; Round <= 1000ULL; Round++)
    {
        // Enter non-preemptible critical section (supports nested calls too)
        Worker->OwnerEngine->DisablePreemption();

        g_SharedPairA = Round;

        // Even if we hit a Safepoint while the watchdog flag is set, the scheduler
        // will defer preemption until EnablePreemption() is called!
        SchedulerEngine::Safepoint();

        g_SharedPairB = Round;

        // Exit critical section: any deferred preemption triggers right here
        Worker->OwnerEngine->EnablePreemption();
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 500, 100);

    g_GuardedTask.Initialize(1, 0, 0, &CriticalSectionTask, nullptr, 32 * 1024);
    g_Cluster.SubmitTaskToNode(&g_GuardedTask);

    while (__atomic_load_n(&g_GuardedTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_GuardedTask.Destroy();

    bool Consistent = (g_SharedPairA == 1000ULL && g_SharedPairB == 1000ULL);

    Logger.WriteText("Step 06 OK: Critical section pair = ");
    Logger.WriteUInt64(g_SharedPairA);
    Logger.WriteText(" / ");
    Logger.WriteUInt64(g_SharedPairB);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate(Consistent ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step06.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step06.exe; .\step06.exe
```

## Expected Output
```text
Step 06 OK: Critical section pair = 1000 / 1000
```

Previous: **[Step 05](step05.md)** | Next: **[Step 07: Cooperative Mutexes (`TaskMutex`)](step07.md)**
