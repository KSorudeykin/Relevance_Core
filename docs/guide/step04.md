# Step 04: Cooperative Preemption (`SchedulerEngine::Safepoint()`)

## How Cooperative Safepoints Share One Core
Unlike an OS kernel, this user-space runtime never uses `SuspendThread` (which can deadlock if a thread holds a lock and breaks Windows Control-Flow Enforcement / CET shadow stacks).

Instead, it uses **cooperative safepoints**:
1. The high-resolution watchdog thread monitors how long each worker has been running its current task (`QuantumStartUs`).
2. When a task exceeds its quantum (`500 µs` below), the watchdog sets a single atomic byte (`Worker->PreemptRequested = 1`) in L1 cache (~10 ns).
3. Inside your compute loop, **`SchedulerEngine::Safepoint()`** checks that L1 flag (~0.5 ns when clear). When set, it swaps registers, XMM state, and TEB stack bounds via `switch_context` (~28 ns) so the next waiting task gets its turn.

## Schematic
```mermaid
flowchart LR
    T1["Task 1 (CPU Loop)"] -->|"Safepoint() (quantum expired)"| SW["28 ns Context Switch"]
    SW --> T2["Task 2 (CPU Loop)"]
    T2 -->|"Safepoint() (quantum expired)"| SW2["28 ns Context Switch"]
    SW2 --> T1
```

## Code (`step04.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_LoopTasks[2];
static volatile uint32_t       g_Finished = 0;

void CpuSpinTask(void*)
{
    volatile uint64_t Acc = 0;

    for (uint64_t Step = 0; Step < 20000000ULL; Step++)
    {
        Acc++;

        // Poll every 1,024 iterations (~0.5 ns fast path).
        // If the watchdog expired our 500 us quantum, yield to the other task!
        if ((Step & 1023ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }

    (void)Acc;
    __atomic_add_fetch(&g_Finished, 1U, __ATOMIC_RELEASE);
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);

    // Start ONLY 1 OS worker thread so both CPU-bound tasks must share it via Safepoint().
    g_Cluster.StartAllNodes(1, 500, 100);

    for (uint32_t Index = 0; Index < 2; Index++)
    {
        g_LoopTasks[Index].Initialize(Index + 1U, 0, 0, &CpuSpinTask, nullptr, 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_LoopTasks[Index]);
    }

    while (__atomic_load_n(&g_Finished, __ATOMIC_ACQUIRE) < 2U)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_LoopTasks[0].Destroy();
    g_LoopTasks[1].Destroy();

    Logger.WriteText("Step 04 OK: 2 CPU loops shared 1 worker! Completed = ");
    Logger.WriteUInt64(g_Finished);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate(0);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step04.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step04.exe; .\step04.exe
```

## Expected Output
```text
Step 04 OK: 2 CPU loops shared 1 worker! Completed = 2
```

Previous: **[Step 03](step03.md)** | Next: **[Step 05: Non-Blocking Task Sleep (`TaskSleepUs`)](step05.md)**
