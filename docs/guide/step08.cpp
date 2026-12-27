// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) static TaskChannel<uint64_t, 4> g_Channel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

static TaskContext g_Sender;   // User-space task control block and 16 KB guard-protected stack
static TaskContext g_Receiver; // User-space task control block and 16 KB guard-protected stack

static uint64_t g_ReceivedSum = 0; // Total sum of messages received across both ChannelSelect::WaitAny channels

void SenderTask(void*)
{
    g_Channel.Send(10);
    g_Channel.Send(20);
    g_Channel.Send(30);
    g_Channel.Close();
}


void ReceiverTask(void*)
{
    uint64_t Value = 0; // Typed payload value

    while (g_Channel.Receive(&Value))
    {
        g_ReceivedSum += Value;
    }
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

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
