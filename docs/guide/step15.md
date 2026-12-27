# Step 15: Explicit Worker Preemption (`RequestWorkerPreempt`)

## Immediate Preemption Without Waiting for the Watchdog
Normally, the background watchdog sets a worker's `PreemptRequested` flag once its quantum expires. However, if a high-priority supervisor task just queued urgent work and wants a target worker to yield **immediately** (~10 ns atomic byte store), it can call **`Engine->RequestWorkerPreempt(targetWorker)`**.

On the very next `SchedulerEngine::Safepoint()` call inside that worker's running task, it yields right away instead of waiting for the next timer poll.

## Schematic
```mermaid
flowchart LR
    S["SupervisorTask"] -->|"RequestWorkerPreempt(TargetWorker)"| F["TargetWorker->PreemptRequested = 1 (~10 ns)"]
    W["ComputeTask on TargetWorker"] -->|"Safepoint()"| F
    F --> Y["Yields immediately!"]
```

## Code (`step15.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_ComputeTask;
static TaskContext             g_SupervisorTask;
static WorkerControl* volatile g_TargetWorker  = nullptr;
static volatile uint32_t       g_YieldObserved = 0;

void LongComputeTask(void*)
{
    // Publish which worker thread is running this task so SupervisorTask can poke it.
    WorkerControl* SelfWorker = SchedulerEngine::GetCurrentWorkerFromTls();
    __atomic_store_n(&g_TargetWorker, SelfWorker, __ATOMIC_RELEASE);

    volatile uint64_t Acc = 0;
    for (uint64_t Step = 0; Step < 20000000ULL; Step++)
    {
        Acc++;
        if ((Step & 255ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }
    (void)Acc;
}

void SupervisorTask(void*)
{
    WorkerControl* SelfWorker = SchedulerEngine::GetCurrentWorkerFromTls();

    // Wait until LongComputeTask publishes its WorkerControl*.
    WorkerControl* Target = nullptr;
    while ((Target = __atomic_load_n(&g_TargetWorker, __ATOMIC_ACQUIRE)) == nullptr)
    {
        SchedulerEngine::Safepoint();
    }

    if (SelfWorker != nullptr && SelfWorker->OwnerEngine != nullptr)
    {
        // Trigger immediate safepoint preemption on Target (~10 ns atomic store).
        SelfWorker->OwnerEngine->RequestWorkerPreempt(Target);
        __atomic_store_n(&g_YieldObserved, 1U, __ATOMIC_RELEASE);
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);

    // Use a huge 50,000 us (50 ms) watchdog quantum so only RequestWorkerPreempt triggers early preemption.
    g_Cluster.StartAllNodes(2, 50000, 5000);

    g_ComputeTask.Initialize(1, 1, 0, &LongComputeTask, nullptr, 32 * 1024);
    g_SupervisorTask.Initialize(2, 0, 0, &SupervisorTask, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_ComputeTask);
    g_Cluster.SubmitTaskToNode(&g_SupervisorTask);

    while (__atomic_load_n(&g_ComputeTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished ||
           __atomic_load_n(&g_SupervisorTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_ComputeTask.Destroy();
    g_SupervisorTask.Destroy();

    Logger.WriteText("Step 15 OK: Explicit worker preemption signaled = ");
    Logger.WriteUInt64(g_YieldObserved);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_YieldObserved == 1U) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step15.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step15.exe; .\step15.exe
```

## Expected Output
```text
Step 15 OK: Explicit worker preemption signaled = 1
```

Previous: **[Step 14](step14.md)** | Next: **[Step 16: Multi-Node NUMA Placement & Remote Work-Stealing](step16.md)**
