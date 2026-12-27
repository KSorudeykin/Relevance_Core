# Step 05: Non-Blocking Task Sleep (`TaskSleepUs`)

## Why You Must Never Call `OsAPI::SleepMilliseconds()` Inside a Task
If a task calls the Windows OS function `OsAPI::SleepMilliseconds(50)`, **the entire OS worker thread goes to sleep** for 50 milliseconds. Any other tasks sitting in that worker's queue are frozen until Windows wakes the OS thread back up.

Instead, tasks call **`SchedulerEngine::TaskSleepUs(microseconds)`**:
1. The task records its wake-up timestamp (`NowUs() + Microseconds`), marks itself `TaskState::Blocked`, and hands the CPU core immediately to the next ready task (~28 ns).
2. In the background, the node's high-resolution `CreateWaitableTimerExW` watchdog checks the sleep list every `PollUs` microseconds.
3. As soon as the timer expires, the watchdog moves the task back onto the worker's ready queue and wakes the worker via `WaitOnAddress`.

## Schematic
```mermaid
flowchart LR
    A["SleeperTask"] -->|"TaskSleepUs(5000)"| B["Worker Thread stays awake!"]
    B --> C["Worker runs other tasks"]
    D["High-Res Watchdog"] -->|"5 ms elapsed"| E["Re-enqueues SleeperTask"]
    E --> F["SleeperTask resumes"]
```

## Code (`step05.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_SleeperTask;
static TaskContext             g_CounterTask;
static volatile uint32_t       g_SleeperDone  = 0;
static volatile uint32_t       g_CounterTicks = 0;

void SleeperRoutine(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls();
    if (Worker != nullptr && Worker->OwnerEngine != nullptr)
    {
        // Park this user-space task for 5,000 microseconds (5 ms).
        // The single OS worker thread immediately switches to CounterRoutine!
        Worker->OwnerEngine->TaskSleepUs(5000);
    }

    __atomic_store_n(&g_SleeperDone, 1U, __ATOMIC_RELEASE);
}

void CounterRoutine(void*)
{
    // Runs on the exact same OS worker thread while SleeperRoutine is asleep.
    while (__atomic_load_n(&g_SleeperDone, __ATOMIC_ACQUIRE) == 0)
    {
        __atomic_add_fetch(&g_CounterTicks, 1U, __ATOMIC_RELAXED);
        SchedulerEngine::Safepoint();
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);

    // Spawn ONLY 1 OS worker thread to prove SleeperRoutine does not block the OS thread.
    g_Cluster.StartAllNodes(1, 500, 100);

    g_SleeperTask.Initialize(1, 0, 0, &SleeperRoutine, nullptr, 32 * 1024);
    g_CounterTask.Initialize(2, 1, 0, &CounterRoutine, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_SleeperTask);
    g_Cluster.SubmitTaskToNode(&g_CounterTask);

    while (__atomic_load_n(&g_CounterTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_SleeperTask.Destroy();
    g_CounterTask.Destroy();

    Logger.WriteText("Step 05 OK: Worker stayed busy while task slept! Counter ticks = ");
    Logger.WriteUInt64(g_CounterTicks);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_CounterTicks > 0U) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step05.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step05.exe; .\step05.exe
```

## Expected Output
```text
Step 05 OK: Worker stayed busy while task slept! Counter ticks = 124580
```
*(Exact tick count will vary based on your CPU speed, proving the worker ran freely during the 5 ms task sleep.)*

Previous: **[Step 04](step04.md)** | Next: **[Step 06: Critical Sections & Preemption Guards](step06.md)**
