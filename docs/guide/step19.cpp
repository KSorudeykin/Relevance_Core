// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"

extern "C" void __main();

extern "C" void* malloc(size_t Size);

extern "C" void free(void* Ptr);

struct TelemetryPacket
{
    uint32_t SensorId; // Originating sensor identifier carried in each NetRingChannel packet
    uint64_t Reading;  // 64-bit sensor measurement value transmitted over zero-syscall NetRingChannel
};

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

static TaskContext g_HeapTask; // User-space task control block and 16 KB guard-protected stack

static volatile uint64_t g_VerifiedSum = 0; // Accumulated sensor sum verified over loopback zero-syscall NetRingChannel

void GuardedHeapWorker(void*)
{
    // 1. Allocate C++ object via overloaded `new` (backed by NUMA-local VirtualAllocExNuma
    //    with a 12 KB PAGE_GUARD + 4 KB PAGE_NOACCESS tail boundary).
    TelemetryPacket* Packet = new TelemetryPacket{7U, 1000ULL}; // Network or channel data packet

    // 2. Allocate raw buffer via `malloc` right-aligned against the PAGE_GUARD boundary.
    uint64_t* Buffer = static_cast<uint64_t*>(malloc(sizeof(uint64_t) * 4ULL)); // Guarded heap buffer pointer allocated via malloc()

    for (uint64_t i = 0; i < 4ULL; i++) // Grid column or primary loop iteration index
    {
        Buffer[i] = (i + 1ULL) * 10ULL;
    }

    uint64_t Sum = Packet->Reading; // Running accumulated sum

    for (uint64_t i = 0; i < 4ULL; i++) // Grid column or primary loop iteration index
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

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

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
