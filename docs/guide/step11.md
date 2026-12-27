# Step 11: Cross-Core C++ Exception Migration

## Why C++ Exceptions Normally Break in User-Space Schedulers
In GCC / MinGW-w64, `throw` and `catch` rely on a hidden thread-local structure (`__cxa_get_globals()`) stored inside the **OS worker thread's TLS**. If Task A catches an exception on **Worker 0**, calls `TaskSleepUs()`, and gets stolen by **Worker 1** when it wakes up, calling `throw;` (rethrow) would normally crash because Worker 1's TLS has no idea an exception was caught!

This runtime solves that automatically:
1. **Zero-CRT `SlabAllocator`:** `libsupc++` allocates exception objects through our lock-free 128-bit `lock cmpxchg16b` slab allocator (`64 B` to `4096 B` arenas) with zero CRT dependencies.
2. **Per-Task Exception TLS Swapping (`ExceptionABI.hpp`):** Every context switch saves the outgoing task's `CaughtExceptions` and `UncaughtExceptions` into `TaskContext::ExceptionState` and installs the incoming task's state.
3. **Unwind-Safe Preemption:** While a task is actively unwinding stack frames (`UncaughtExceptions != 0`), `PollPreemption()` automatically defers any safepoint preemptions until the `catch` block is entered.

## Schematic
```mermaid
flowchart LR
    A["Worker 0: throw MyError{777}"] --> B["Worker 0: catch & TaskSleepUs(2000)"]
    B -->|"ExceptionState saved in TaskContext"| C["Work-Stealing Migration"]
    C -->|"ExceptionState restored on Worker 1"| D["Worker 1: rethrow (throw;) & outer catch"]
```

## Code (`step11.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

struct DomainError
{
    uint32_t Code;
};

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_ExTask;
static volatile uint32_t       g_CaughtCode = 0;

void ExceptionMigrationTask(void*)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls();

    try
    {
        try
        {
            // Allocates from lock-free SlabAllocator and unwinds into inner catch.
            throw DomainError{ 777U };
        }
        catch (const DomainError& Err)
        {
            // Sleep mid-catch: another OS worker thread can steal this task on wakeup!
            if (Worker != nullptr && Worker->OwnerEngine != nullptr)
            {
                Worker->OwnerEngine->TaskSleepUs(2000);
            }

            if (Err.Code == 777U)
            {
                // Rethrow depends on per-task ExceptionState having migrated intact.
                throw;
            }
        }
    }
    catch (const DomainError& Rethrown)
    {
        __atomic_store_n(&g_CaughtCode, Rethrown.Code, __ATOMIC_RELEASE);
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

    g_ExTask.Initialize(1, 0, 0, &ExceptionMigrationTask, nullptr, 32 * 1024);
    g_Cluster.SubmitTaskToNode(&g_ExTask);

    while (__atomic_load_n(&g_ExTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_ExTask.Destroy();

    Logger.WriteText("Step 11 OK: Cross-core rethrown exception code = ");
    Logger.WriteUInt64(g_CaughtCode);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_CaughtCode == 777U) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step11.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step11.exe; .\step11.exe
```

## Expected Output
```text
Step 11 OK: Cross-core rethrown exception code = 777
```

Previous: **[Step 10](step10.md)** | Next: **[Step 12: Live Scheduling Discipline Hot-Swapping](step12.md)**
