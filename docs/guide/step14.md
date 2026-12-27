# Step 14: Dynamic Quantum Tuning (`SetClusterQuantumUs`)

## Why Tune the Quantum at Runtime?
Different phases of an application have opposite timing needs:
* **Batch / Throughput Phase:** A longer quantum (e.g., `2000 µs` = 2 ms) reduces context-switch frequency so CPU caches stay hot.
* **Interactive / Low-Latency Phase:** A shorter quantum (e.g., `100 µs` = 0.1 ms) forces rapid cooperative preemption so newly arrived tasks never wait long for a core.

Calling **`g_Cluster.SetClusterQuantumUs(newQuantumUs)`** updates the quantum threshold atomically across every NUMA node's watchdog while workers are running—with zero thread restarts.

## Schematic
```mermaid
flowchart LR
    A["StartAllNodes(Quantum = 2000 us)"] --> B["Batch Phase (fewer preempts)"]
    B -->|"SetClusterQuantumUs(100)"| C["Low-Latency Phase (rapid preempts)"]
    C --> D["StopAllNodes() & Telemetry"]
```

## Code (`step14.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_LoopTasks[2];
static volatile uint32_t       g_Finished = 0;

void ComputeLoop(void*)
{
    volatile uint64_t Acc = 0;

    for (uint64_t Step = 0; Step < 25000000ULL; Step++)
    {
        Acc++;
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

    // Start with a relaxed 2000 us (2 ms) quantum on 1 worker thread.
    g_Cluster.StartAllNodes(1, 2000, 100);

    for (uint32_t Index = 0; Index < 2; Index++)
    {
        g_LoopTasks[Index].Initialize(Index + 1U, 0, 0, &ComputeLoop, nullptr, 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_LoopTasks[Index]);
    }

    // Let tasks run briefly under the 2000 us quantum, then tighten to 100 us mid-flight.
    OsAPI::SleepMilliseconds(10);
    g_Cluster.SetClusterQuantumUs(100);

    while (__atomic_load_n(&g_Finished, __ATOMIC_ACQUIRE) < 2U)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_LoopTasks[0].Destroy();
    g_LoopTasks[1].Destroy();

    Logger.WriteText("Step 14 OK: Dynamically tightened quantum from 2000 us to 100 us!\r\n");
    Logger.WriteClusterTelemetry(&g_Cluster);

    OsAPI::TerminateProcessImmediate(0);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step14.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step14.exe; .\step14.exe
```

## Expected Output
```text
Step 14 OK: Dynamically tightened quantum from 2000 us to 100 us!

[Hardware RDTSC & Cooperative Safepoint Preemption Telemetry]
  Node 0 | Worker 0 -> Switches: ... | Safepoint Preempts: ... (Deferred: 0) | Switch (Min/Avg/Max ns): 28/... | Steal (ns): ...
```

Previous: **[Step 13](step13.md)** | Next: **[Step 15: Explicit Worker Preemption (`RequestWorkerPreempt`)](step15.md)**
