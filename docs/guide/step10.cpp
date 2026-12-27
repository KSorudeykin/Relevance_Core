// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) static TaskChannel<uint64_t, 4> g_DataChan; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) static TaskChannel<uint32_t, 4> g_StopChan; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

static TaskContext g_Producer; // User-space task control block and 16 KB guard-protected stack
static TaskContext g_Mux;      // User-space task control block and 16 KB guard-protected stack

static uint64_t g_Sum = 0; // Total sum received across the Channel::Close() broadcast demonstration

void ProducerTask(void*)
{
    g_DataChan.Send(100);
    g_DataChan.Send(200);

    g_StopChan.Send(999);
}


void MuxTask(void*)
{
    IChannelSelectable* Watched[2] = {&g_DataChan, &g_StopChan}; // Array of selectable channel pointers passed to WaitAny

    while (true)
    {
        int32_t ReadyIndex = ChannelSelect::WaitAny(Watched, 2); // Zero-based Ready element index

        if (ReadyIndex == 0)
        {
            uint64_t Item = 0; // Dequeued or constructed message item

            while (g_DataChan.TryReceive(&Item))
            {
                g_Sum += Item;
            }
        }

        else if (ReadyIndex == 1)
        {
            uint64_t Leftover = 0; // Residual buffered item drained after stop signal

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

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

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
