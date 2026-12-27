# Step 07: Cooperative Mutexes (`TaskMutex`)

## How `TaskMutex` Differs from an OS Mutex or Spinlock
If 4 tasks contend on a traditional spinlock, 3 CPU cores burn 100% power spinning in circles. If they contend on a Win32 `CRITICAL_SECTION`, the OS kernel puts the entire worker thread to sleep.

**`TaskMutex`** gives you the best of both worlds:
1. **Uncontended Fast Path:** Uses a single atomic compare-and-swap (`CAS`) instruction (~5 ns) with zero kernel calls.
2. **Contended Cooperative Parking:** If another task already owns the lock, your task appends itself to the mutex's FIFO wait queue, marks itself `Blocked`, and **yields its OS worker thread** to other runnable tasks. When the owner calls `Unlock()`, it pops the next waiting task and wakes it up cleanly.

## Schematic
```mermaid
flowchart TD
    T1["Task 1: Lock()"] -->|"CAS 0 -> 1 (Success)"| CS["Critical Section"]
    T2["Task 2: Lock()"] -->|"Contended -> Parks on FIFO queue"| Y["Worker runs Task 3"]
    CS -->|"Unlock()"| W["Wakes Task 2"]
    W --> T2
```

## Code (`step07.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskSync.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
alignas(64) static TaskMutex   g_Mutex;
static TaskContext             g_Workers[4];
static uint64_t                g_NonAtomicCounter = 0;

void ContendedCounterTask(void*)
{
    for (uint32_t i = 0; i < 1000; i++)
    {
        g_Mutex.Lock();

        // Plain non-atomic read-modify-write protected by TaskMutex
        uint64_t Temp = g_NonAtomicCounter;
        SchedulerEngine::Safepoint(); // Force context switches while holding the lock!
        g_NonAtomicCounter = Temp + 1ULL;

        g_Mutex.Unlock();
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(4, 500, 100);
    g_Mutex.Initialize();

    for (uint32_t Index = 0; Index < 4; Index++)
    {
        g_Workers[Index].Initialize(Index + 1U, 0, 0, &ContendedCounterTask, nullptr, 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_Workers[Index]);
    }

    for (uint32_t Index = 0; Index < 4; Index++)
    {
        while (__atomic_load_n(&g_Workers[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }
    }

    g_Cluster.StopAllNodes();
    for (uint32_t Index = 0; Index < 4; Index++)
    {
        g_Workers[Index].Destroy();
    }

    Logger.WriteText("Step 07 OK: TaskMutex counter (Expected 4000) = ");
    Logger.WriteUInt64(g_NonAtomicCounter);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_NonAtomicCounter == 4000ULL) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step07.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step07.exe; .\step07.exe
```

## Expected Output
```text
Step 07 OK: TaskMutex counter (Expected 4000) = 4000
```

Previous: **[Step 06](step06.md)** | Next: **[Step 08: Lock-Free CSP Message Passing (`TaskChannel`)](step08.md)**
