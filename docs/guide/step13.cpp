// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) static TaskChannel<uint64_t, 8> g_Pipe; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

static TaskContext g_Producers[2]; // User-space task control block and 16 KB guard-protected stack
static TaskContext g_Consumer;     // User-space task control block and 16 KB guard-protected stack

static uint64_t g_FinalSum = 0; // Final accumulated sum verified in the multi-node NUMA affinity tutorial

void TelemetryProducer(void* Arg)
{
    uint64_t Base = reinterpret_cast<uintptr_t>(Arg); // Base sequence offset passed to telemetry producer task

    for (uint64_t i = 1; i <= 5000ULL; i++) // Grid column or primary loop iteration index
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
    uint64_t Item = 0; // Dequeued or constructed message item

    for (uint32_t Count = 0; Count < 10000U; Count++) // Number of elements or completed items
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

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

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

    Logger.WriteClusterTelemetry(&g_Cluster);

    OsAPI::TerminateProcessImmediate(0);
}
