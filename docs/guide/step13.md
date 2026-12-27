# Step 13: Hardware `RDTSC` Telemetry

## Measuring Nanosecond Context Switches & Work Steals
When tuning high-frequency systems, millisecond timers are far too coarse. At startup, each node's `Watchdog` calibrates the x86-64 invariant Time Stamp Counter (`RDTSC`) against `QueryPerformanceCounter` so every worker thread records exact CPU cycle counts with zero syscalls:

* **`Switches`:** Total context-switch evaluations performed on that worker.
* **`Safepoint Preempts (Deferred)`:** How many times the watchdog expired a quantum and preempted a task (`Deferred` shows how many times preemption waited because a task was inside `DisablePreemption()` or unwinding an exception).
* **`Switch (Min/Avg/Max ns)`:** Hardware nanosecond latency of saving registers/XMM/TEB bounds and switching stacks (`~28 ns` minimum).
* **`Steal (ns)`:** Average nanosecond cost of stealing a runnable task from another worker's queue (`TrySteal`).

Calling **`Logger.WriteClusterTelemetry(&g_Cluster)`** after `StopAllNodes()` prints the full per-node, per-worker hardware report.

## Schematic
```mermaid
flowchart LR
    A["StopAllNodes()"] --> B["Logger.WriteClusterTelemetry(&g_Cluster)"]
    B --> C["Switches & Preempts"]
    B --> D["Switch Latency (Min/Avg/Max ns)"]
    B --> E["Work-Steal Latency (ns)"]
```

## Code (`step13.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster              g_Cluster;
alignas(64) static TaskChannel<uint64_t, 8> g_Pipe;
static TaskContext                          g_Producers[2];
static TaskContext                          g_Consumer;
static uint64_t                             g_FinalSum = 0;

void TelemetryProducer(void* Arg)
{
    uint64_t Base = reinterpret_cast<uintptr_t>(Arg);
    for (uint64_t i = 1; i <= 5000ULL; i++)
    {
        g_Pipe.Send(Base + i);
        if ((i & 63ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }
}

void TelemetryConsumer(void*)
{
    uint64_t Item = 0;
    for (uint32_t Count = 0; Count < 10000U; Count++)
    {
        if (g_Pipe.Receive(&Item))
        {
            g_FinalSum += Item;
        }
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(4, 1000, 200);
    g_Pipe.Initialize();

    g_Consumer.Initialize(10, 0, 0, &TelemetryConsumer, nullptr, 32 * 1024);
    g_Cluster.SubmitTaskToNode(&g_Consumer);

    g_Producers[0].Initialize(1, 1, 0, &TelemetryProducer, reinterpret_cast<void*>(0ULL), 32 * 1024);
    g_Producers[1].Initialize(2, 1, 0, &TelemetryProducer, reinterpret_cast<void*>(10000ULL), 32 * 1024);
    g_Cluster.SubmitTaskToNode(&g_Producers[0]);
    g_Cluster.SubmitTaskToNode(&g_Producers[1]);

    while (__atomic_load_n(&g_Consumer.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Pipe.Close();
    g_Cluster.StopAllNodes();

    g_Consumer.Destroy();
    g_Producers[0].Destroy();
    g_Producers[1].Destroy();

    Logger.WriteText("Step 13 OK: Final Sum = ");
    Logger.WriteUInt64(g_FinalSum);
    Logger.WriteText("\r\n");

    // Print full hardware RDTSC telemetry across all NUMA nodes and workers
    Logger.WriteClusterTelemetry(&g_Cluster);

    OsAPI::TerminateProcessImmediate(0);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step13.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step13.exe; .\step13.exe
```

## Expected Output
```text
Step 13 OK: Final Sum = 75005000

[Hardware RDTSC & Cooperative Safepoint Preemption Telemetry]
  Node 0 | Worker 0 -> Switches: ... | Safepoint Preempts: ... (Deferred: 0) | Switch (Min/Avg/Max ns): 28/... | Steal (ns): ...
  Node 0 | Worker 1 -> Switches: ... | Safepoint Preempts: ... (Deferred: 0) | Switch (Min/Avg/Max ns): 28/... | Steal (ns): ...
  Node 0 | Worker 2 -> Switches: ... | Safepoint Preempts: ... (Deferred: 0) | Switch (Min/Avg/Max ns): 28/... | Steal (ns): ...
  Node 0 | Worker 3 -> Switches: ... | Safepoint Preempts: ... (Deferred: 0) | Switch (Min/Avg/Max ns): 28/... | Steal (ns): ...
```

Previous: **[Step 12](step12.md)** | Back to **[Guide Index](README.md)**
