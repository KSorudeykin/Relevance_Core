# Step 19: Hardware-Guarded Dynamic Memory (`malloc` / `new` & `PAGE_NOACCESS` Quarantine)

## How Task Heap Allocations Are Protected in Hardware
Standard C/C++ heap allocators place blocks side-by-side in shared arenas, meaning a 1-byte buffer overflow silently corrupts neighboring allocations and a use-after-free silently reads or overwrites recycled objects.

In this Zero-CRT runtime, **`SlabAllocator.cpp`** overrides `malloc`, `free`, `realloc`, and global C++ `operator new` / `operator delete` with **hardware MMU page-level protection**:

1. **NUMA-Local Page Allocation (`VirtualAllocExNuma`):** Every allocation is placed on the calling task's `PreferredNumaNode` with a dedicated 4 KB metadata header page followed by the payload page(s) and a **16 KB hardware tail guard (`12 KB PAGE_GUARD` + `4 KB PAGE_NOACCESS`)**.
2. **Right-Aligned Overflow Tripwire (`0x57AC0F10`):** Your buffer pointer is right-aligned directly against the `12 KB PAGE_GUARD` boundary. Writing even 1 byte past the end immediately triggers `StackGuardVectoredHandler` (`Exit Code: 0x57AC0F10`).
3. **Per-Task Ownership & Double-Free Trap (`0xBADC0DE`):** Each allocation records `OwnerTask` and an atomic `Magic` header (`0x51AB51ABU` → `0xF3EEF3EEU`). Cross-task frees or double-frees terminate immediately with `0xBADC0DE`.
4. **Immediate `PAGE_NOACCESS` Quarantine:** Calling `free()` or `delete` flips the payload page(s) to `PAGE_NOACCESS`, causing any subsequent use-after-free read or write to fault immediately in hardware.

## Schematic
```text
┌───────────────────┬──────────────────────────────────┬──────────────────┬──────────────────┐
│ 4 KB Header Page  │ User Payload (Right-Aligned) ──► │ 12 KB PAGE_GUARD │ 4 KB PAGE_NOACCESS│
│ (OwnerTask/Magic) │ (Flips to PAGE_NOACCESS on free) │ (Trap 0x57AC0F10)│ (Hard Floor)     │
└───────────────────┴──────────────────────────────────┴──────────────────┴──────────────────┘
```

## Code (`step19.cpp`)
```cpp
// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();
extern "C" void* malloc(size_t Size);
extern "C" void  free(void* Ptr);

struct TelemetryPacket
{
    uint32_t SensorId;
    uint64_t Reading;
};

alignas(64) static NumaCluster g_Cluster;
static TaskContext             g_HeapTask;
static volatile uint64_t       g_VerifiedSum = 0;

void GuardedHeapWorker(void*)
{
    // 1. Allocate C++ object via overloaded `new` (backed by NUMA-local VirtualAllocExNuma
    //    with a 12 KB PAGE_GUARD + 4 KB PAGE_NOACCESS tail boundary).
    TelemetryPacket* Packet = new TelemetryPacket{ 7U, 1000ULL };

    // 2. Allocate raw buffer via `malloc` right-aligned against the PAGE_GUARD boundary.
    uint64_t* Buffer = static_cast<uint64_t*>(malloc(sizeof(uint64_t) * 4ULL));
    for (uint64_t i = 0; i < 4ULL; i++)
    {
        Buffer[i] = (i + 1ULL) * 10ULL;
    }

    uint64_t Sum = Packet->Reading;
    for (uint64_t i = 0; i < 4ULL; i++)
    {
        Sum += Buffer[i];
    }

    __atomic_store_n(&g_VerifiedSum, Sum, __ATOMIC_RELEASE);

    // 3. Free both allocations: validates per-task ownership & Magic header, then flips
    //    payload pages to PAGE_NOACCESS so any use-after-free faults immediately.
    free(Buffer);
    delete Packet;
}

extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger;
    Logger.Initialize();

    TriangularDiscipline Policy;
    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 1000, 200);

    g_HeapTask.Initialize(1, 0, 0, &GuardedHeapWorker, nullptr, 32 * 1024);
    g_Cluster.SubmitTaskToNode(&g_HeapTask);

    while (__atomic_load_n(&g_HeapTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();
    g_HeapTask.Destroy();

    // Expected: 1000 + (10 + 20 + 30 + 40) = 1100
    Logger.WriteText("Step 19 OK: Guarded heap sum (Expected 1100) = ");
    Logger.WriteUInt64(g_VerifiedSum);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((g_VerifiedSum == 1100ULL) ? 0U : 1U);
}
```

## Compile & Run
```powershell
$inc = @("-Isrc/runtime/arch", "-Isrc/runtime/core", "-Isrc/runtime/ipc", "-Isrc/runtime/sync", "-Isrc/runtime/telemetry")
$src = @("src/runtime/mem/CrtStubs.cpp", "src/runtime/mem/SlabAllocator.cpp", "src/runtime/core/TaskAndWorker.cpp", "src/runtime/sync/TaskMutex.cpp", "src/runtime/sync/TaskSync.cpp", "src/runtime/core/SchedulingDiscipline.cpp", "src/runtime/core/TriangularQueue.cpp", "src/runtime/core/WatchdogWin64.cpp", "src/runtime/core/WatchdogPreemptWin64.cpp", "src/runtime/core/SchedulerBootstrap.cpp", "src/runtime/core/SchedulerEngine.cpp", "src/runtime/core/SchedulerExecution.cpp", "src/runtime/telemetry/SchedulerTelemetry.cpp", "src/runtime/core/NumaCluster.cpp", "src/runtime/ipc/ProcessGroup.cpp", "src/runtime/arch/switch_win64.S", "docs/guide/step19.cpp")
g++ -std=c++20 -mcx16 -O2 -DPURE_SAFEPOINT_BUILD $inc -fno-rtti -fno-stack-protector -fno-tree-loop-distribute-patterns -nostdlib -Wl,-e,mainCRTStartup $src -lsupc++ -lgcc_s -lgcc -lkernel32 -lntdll -lsynchronization -o build/step19.exe; .\build\step19.exe
```

## Expected Output
```text
Step 19 OK: Guarded heap sum (Expected 1100) = 1100
```

Previous: **[Step 18](step18.md)** | Back to **[19-Step Guide Index](README.md)**
