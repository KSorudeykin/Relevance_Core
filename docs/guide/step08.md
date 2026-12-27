# Step 08: Lock-Free CSP Message Passing (`TaskChannel`)

## Communicating by Sharing Messages, Not Memory
Instead of protecting shared variables with locks, Communicating Sequential Processes (CSP) lets tasks pass ownership of values through typed channels: **`TaskChannel<ItemType, Capacity>`**.

Under the hood, `TaskChannel` is a bounded, lock-free Vyukov Multi-Producer Multi-Consumer (MPMC) ring buffer:
1. **Power-of-2 Capacity:** `Capacity` must be a power of 2 (`2`, `4`, `8`, `16`, ...) so slot indexing wraps with a single bitwise `AND`.
2. **Automatic Cooperative Parking:**
   * If all slots are full when you call **`Send(value)`**, your task parks itself (`TaskState::Blocked`) and yields its CPU core to other tasks until a receiver frees a slot.
   * If the channel is empty when you call **`Receive(&out)`**, your task parks itself until a sender pushes an item or calls **`Close()`**.
3. **Graceful Channel Shutdown:** Calling `Close()` wakes every waiting sender and receiver. `Receive()` continues draining any items already sitting in the buffer, and once empty, returns `false` so receiver loops exit cleanly.

## Schematic
```mermaid
flowchart LR
    S["SenderTask"] -->|"Send(10, 20, 30) + Close()"| C["TaskChannel<uint64_t, 4>"]
    C -->|"Receive(&Val)"| R["ReceiverTask (Sum = 60)"]
```

## Code (`step08.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster              g_Cluster;
alignas(64) static TaskChannel<uint64_t, 4> g_Channel;
static TaskContext                          g_Sender;
static TaskContext                          g_Receiver;
static uint64_t                             g_ReceivedSum = 0;

void SenderTask(void*)
{
    g_Channel.Send(10);
    g_Channel.Send(20);
    g_Channel.Send(30);

    // Signal that no further items will be sent.
    g_Channel.Close();
}

void ReceiverTask(void*)
{
    uint64_t Value = 0;

    // Drains all 3 items, then returns false once closed & empty.
    while (g_Channel.Receive(&Value))
    {
        g_ReceivedSum += Value;
    }
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();
    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 1000, 200);
    g_Channel.Initialize();

    g_Sender.Initialize(1, 0, 0, &SenderTask, nullptr, 32 * 1024);
    g_Receiver.Initialize(2, 0, 0, &ReceiverTask, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_Sender);
    g_Cluster.SubmitTaskToNode(&g_Receiver);

    while (__atomic_load_n(&g_Receiver.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_Sender.Destroy();
    g_Receiver.Destroy();

    Logger.WriteText("Step 08 OK: Channel sum (Expected 60) = ");
    Logger.WriteUInt64(g_ReceivedSum);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_ReceivedSum == 60ULL) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step08.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step08.exe; .\step08.exe
```

## Expected Output
```text
Step 08 OK: Channel sum (Expected 60) = 60
```

Previous: **[Step 07](step07.md)** | Next: **[Step 09: Non-Blocking Channel Polling (`TrySend` & `TryReceive`)](step09.md)**

