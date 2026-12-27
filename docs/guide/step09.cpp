// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) static TaskChannel<uint32_t, 4> g_Ring; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

static TaskContext g_PollTask; // User-space task control block and 16 KB guard-protected stack

static uint32_t g_AcceptedCount = 0; // Count of items accepted via non-blocking TrySend before channel filled
static uint32_t g_DrainedCount  = 0; // Count of items drained via non-blocking TryReceive until empty

void NonBlockingPollTask(void*)
{
    for (uint32_t Item = 1; Item <= 6; Item++) // Dequeued or constructed message item
    {
        if (g_Ring.TrySend(Item))
        {
            g_AcceptedCount++;
        }
    }

    uint32_t Out = 0; // Output variable receiving each item dequeued by TryReceive

    while (g_Ring.TryReceive(&Out))
    {
        g_DrainedCount++;
    }
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(1, 1000, 200);

    g_Ring.Initialize();

    g_PollTask.Initialize(1, 0, 0, &NonBlockingPollTask, nullptr, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_PollTask);

    while (__atomic_load_n(&g_PollTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_Cluster.StopAllNodes();

    g_PollTask.Destroy();

    Logger.WriteText("Step 09 OK: Accepted = ");
    Logger.WriteUInt64(g_AcceptedCount);
    Logger.WriteText(", Drained = ");
    Logger.WriteUInt64(g_DrainedCount);
    Logger.WriteText("\r\n");

    bool Ok = (g_AcceptedCount == 4U && g_DrainedCount == 4U); // True when accepted and drained item counts match expected bounds

    OsAPI::TerminateProcessImmediate(Ok ? 0U : 1U);
}
