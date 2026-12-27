# Step 18: Hardware-Isolated Process Groups (`ProcessGroupManager` & `SharedRingChannel`)

## When Tasks Need Hardware MMU Isolation
Inside a single `NumaCluster`, all tasks share the same process address space—which allows zero-copy pointer passing and ~28 ns context switches. However, if you run untrusted plugins or want strict fault containment so a crash in one task group cannot touch another group's memory, Windows enforces hardware MMU (`CR3`) page-table isolation at the **process boundary**.

This framework automates multi-process isolation with two primitives:
1. **`ProcessGroupManager`:** Self-launches isolated child instances of your executable (`--group=1`, `--group=2`, ...) attached to a Windows Job Object (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`), guaranteeing that Windows automatically terminates all child processes if the parent supervisor exits.
2. **`SharedRingChannel<ItemType, Capacity>`:** Maps a pointer-free Vyukov MPMC ring buffer across processes via `CreateFileMappingW` + `MapViewOfFile` so isolated groups can exchange typed messages without kernel locks.

## Schematic
```mermaid
flowchart LR
    P["Parent Supervisor (Group 0)"] -->|"SpawnGroup(1)"| G1["Child Process: Group 1"]
    P -->|"SpawnGroup(2)"| G2["Child Process: Group 2"]
    G1 -->|"Send(1..20)"| R["SharedRingChannel (Named Shared Memory)"]
    R -->|"Receive(&Msg)"| G2
```

## Code (`step18.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "ProcessGroup.hpp"
#include "SharedRingChannel.hpp"

extern "C" void __main();

struct IpcMessage
{
    uint32_t SenderGroup;
    uint64_t Value;
};

alignas(64) static NumaCluster                g_Cluster;
alignas(64) static ProcessGroupManager        g_Groups;
static SharedRingChannel<IpcMessage, 8>       g_IpcRing;
static TaskContext                            g_WorkerTask;
static volatile uint64_t                      g_ReceivedTotal = 0;

void Group1SenderRoutine(void*)
{
    for (uint64_t Step = 1; Step <= 20ULL; Step++)
    {
        IpcMessage Msg = { 1U, Step };
        g_IpcRing.Send(Msg);
        SchedulerEngine::Safepoint();
    }
    g_IpcRing.Close();
}

void Group2ReceiverRoutine(void*)
{
    IpcMessage Msg = {};
    uint64_t   Sum = 0;

    while (g_IpcRing.Receive(&Msg))
    {
        Sum += Msg.Value;
    }

    __atomic_store_n(&g_ReceivedTotal, Sum, __ATOMIC_RELEASE);
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger;
    Logger.Initialize();

    // Returns 0 in parent supervisor, or 1 / 2 in spawned child group processes.
    uint32_t GroupId = ProcessGroupManager::ParseCurrentGroupId();

    // =========================================================================
    // Role 0: Parent Supervisor Process
    // =========================================================================
    if (GroupId == 0)
    {
        if (!g_IpcRing.OpenOrCreate("Step18IpcRing", true))
        {
            OsAPI::TerminateProcessImmediate(1);
        }

        if (!g_Groups.Initialize() ||
            !g_Groups.SpawnGroup(1, "Step18IpcRing") ||
            !g_Groups.SpawnGroup(2, "Step18IpcRing"))
        {
            g_Groups.Destroy();
            g_IpcRing.Destroy();
            OsAPI::TerminateProcessImmediate(1);
        }

        uint32_t FirstError = 0;
        uint32_t Failed     = g_Groups.WaitAllGroups(&FirstError);

        g_Groups.Destroy();
        g_IpcRing.Destroy();

        Logger.WriteText("Step 18 OK: Isolated process groups completed! Failed = ");
        Logger.WriteUInt64(Failed);
        Logger.WriteText("\r\n");

        OsAPI::TerminateProcessImmediate((Failed == 0U) ? 0U : FirstError);
    }

    // =========================================================================
    // Role 1 & 2: Hardware-Isolated Child Group Processes
    // =========================================================================
    if (!g_IpcRing.OpenOrCreate("Step18IpcRing", false))
    {
        OsAPI::TerminateProcessImmediate(2);
    }

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(1, 1000, 200);

    if (GroupId == 1U)
    {
        g_WorkerTask.Initialize(1, 0, 0, &Group1SenderRoutine, nullptr, 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_WorkerTask);

        while (__atomic_load_n(&g_WorkerTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }

        g_Cluster.StopAllNodes();
        g_WorkerTask.Destroy();
        g_IpcRing.Destroy();
        OsAPI::TerminateProcessImmediate(0);
    }
    else if (GroupId == 2U)
    {
        g_WorkerTask.Initialize(1, 0, 0, &Group2ReceiverRoutine, nullptr, 32 * 1024);
        g_Cluster.SubmitTaskToNode(&g_WorkerTask);

        while (__atomic_load_n(&g_WorkerTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }

        g_Cluster.StopAllNodes();
        g_WorkerTask.Destroy();
        g_IpcRing.Destroy();

        Logger.WriteText("  [Group 2] Isolated sum (Expected 210) = ");
        Logger.WriteUInt64(g_ReceivedTotal);
        Logger.WriteText("\r\n");

        OsAPI::TerminateProcessImmediate((g_ReceivedTotal == 210ULL) ? 0U : 3U);
    }

    OsAPI::TerminateProcessImmediate(4);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/ipc", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/ipc/ProcessGroup.cpp", "src/runtime/arch/switch_win64.S", "docs/guide/step18.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -fno-tree-loop-distribute-patterns -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o build/step18.exe; .\build\step18.exe
```

## Expected Output
```text
  [Group 2] Isolated sum (Expected 210) = 210
Step 18 OK: Isolated process groups completed! Failed = 0
```

Previous: **[Step 17](step17.md)** | Next: **[Step 19: Hardware-Guarded Dynamic Memory](step19.md)**

