# Step 10: Multi-Channel Multiplexing (`ChannelSelect::WaitAny`)

## Waiting on Heterogeneous Channels Without Polling
What if a worker task needs to process data from `g_DataChan` while simultaneously listening for an urgent shutdown command on `g_StopChan`? If it calls `g_DataChan.Receive()`, it could stay blocked forever even after `g_StopChan` receives a stop signal.

**`ChannelSelect::WaitAny(channels, count)`** solves this cleanly with **zero heap allocations**:
1. You pass an array of up to **16 `IChannelSelectable*` pointers** (they can even carry completely different C++ payload types, such as `uint64_t` and `uint32_t`).
2. `WaitAny()` checks if any channel is already ready. If none are ready, it stack-allocates a `SelectTicket`, links wait nodes into every watched channel atomically, and **parks your task** until the very first channel receives data or closes.
3. It unlinks all losing wait nodes automatically and returns the array index (`0`, `1`, ...) of the winning channel.

## Schematic
```mermaid
flowchart LR
    P["ProducerTask"] -->|"Send(100, 200)"| D["g_DataChan (Index 0)"]
    P -->|"Send(999)"| K["g_StopChan (Index 1)"]
    D --> S["ChannelSelect::WaitAny()"]
    K --> S
    S --> M["MuxTask (Total = 300)"]
```

## Code (`step10.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster              g_Cluster;
alignas(64) static TaskChannel<uint64_t, 4> g_DataChan;
alignas(64) static TaskChannel<uint32_t, 4> g_StopChan;
static TaskContext                          g_Producer;
static TaskContext                          g_Mux;
static uint64_t                             g_Sum = 0;

void ProducerTask(void*)
{
    g_DataChan.Send(100);
    g_DataChan.Send(200);
    g_StopChan.Send(999); // Tell MuxTask to exit
}

void MuxTask(void*)
{
    IChannelSelectable* Watched[2] = { &g_DataChan, &g_StopChan };

    while (true)
    {
        // Parks until either g_DataChan (0) or g_StopChan (1) becomes ready.
        int32_t ReadyIndex = ChannelSelect::WaitAny(Watched, 2);

        if (ReadyIndex == 0)
        {
            uint64_t Item = 0;
            while (g_DataChan.TryReceive(&Item))
            {
                g_Sum += Item;
            }
        }
        else if (ReadyIndex == 1)
        {
            // Drain any residual data items that arrived before the stop command.
            uint64_t Leftover = 0;
            while (g_DataChan.TryReceive(&Leftover))
            {
                g_Sum += Leftover;
            }
            break;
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
    g_Cluster.StartAllNodes(2, 1000, 200);
    g_DataChan.Initialize();
    g_StopChan.Initialize();

    g_Mux.Initialize(1, 0, 0, &MuxTask, nullptr, 32 * 1024);
    g_Producer.Initialize(2, 1, 0, &ProducerTask, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_Mux);
    g_Cluster.SubmitTaskToNode(&g_Producer);

    while (__atomic_load_n(&g_Mux.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_DataChan.Close();
    g_StopChan.Close();
    g_Cluster.StopAllNodes();
    g_Mux.Destroy();
    g_Producer.Destroy();

    Logger.WriteText("Step 10 OK: Select total (Expected 300) = ");
    Logger.WriteUInt64(g_Sum);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_Sum == 300ULL) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/arch/switch_win64.S", "step10.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o step10.exe; .\step10.exe
```

## Expected Output
```text
Step 10 OK: Select total (Expected 300) = 300
```

Previous: **[Step 09](step09.md)** | Next: **[Step 11: Cross-Core C++ Exception Migration](step11.md)**