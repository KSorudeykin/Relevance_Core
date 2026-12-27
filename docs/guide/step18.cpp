// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "ProcessGroup.hpp"
#include "SharedRingChannel.hpp"

extern "C" void __main();

struct IpcMessage
{
    uint32_t SenderGroup; // Originating process group ID embedded in each cross-process IPC message
    uint64_t Value;       // Typed payload value
};

alignas(64) static NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) static ProcessGroupManager g_Groups; // Supervisor managing hardware-isolated child process lifetimes

static SharedRingChannel<IpcMessage, 8> g_IpcRing; // Cross-process lock-free ring buffer mapped over OS shared memory

static TaskContext g_WorkerTask; // User-space task control block and 16 KB guard-protected stack

static volatile uint64_t g_ReceivedTotal = 0; // Total sum verified inside isolated Group 2 from Group 1 shared-memory IPC

void Group1SenderRoutine(void*)
{
    for (uint64_t Step = 1; Step <= 20ULL; Step++) // Current simulation or iteration step index
    {
        IpcMessage Msg = {1U, Step}; // IPC message payload

        g_IpcRing.Send(Msg);

        SchedulerEngine::Safepoint();
    }

    g_IpcRing.Close();
}


void Group2ReceiverRoutine(void*)
{
    IpcMessage Msg = {}; // IPC message payload

    uint64_t Sum = 0; // Running accumulated sum

    while (g_IpcRing.Receive(&Msg))
    {
        Sum += Msg.Value;
    }

    __atomic_store_n(&g_ReceivedTotal, Sum, __ATOMIC_RELEASE);
}


extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    uint32_t GroupId = ProcessGroupManager::ParseCurrentGroupId(); // Parsed child process group identifier (0 = parent supervisor)

    // Role 0: Parent supervisor process
    if (GroupId == 0)
    {
        if (!g_IpcRing.OpenOrCreate("Step18IpcRing", true))
        {
            OsAPI::TerminateProcessImmediate(1);
        }

        if (!g_Groups.Initialize() || !g_Groups.SpawnGroup(1, "Step18IpcRing") || !g_Groups.SpawnGroup(2, "Step18IpcRing"))
        {
            g_Groups.Destroy();

            g_IpcRing.Destroy();

            OsAPI::TerminateProcessImmediate(1);
        }

        uint32_t FirstError = 0;                                   // First non-zero exit code returned by a child group
        uint32_t Failed     = g_Groups.WaitAllGroups(&FirstError); // Count of child processes or ranks that exited with non-zero status

        g_Groups.Destroy();

        g_IpcRing.Destroy();

        Logger.WriteText("Step 18 OK: Isolated process groups completed! Failed = ");
        Logger.WriteUInt64(Failed);
        Logger.WriteText("\r\n");

        OsAPI::TerminateProcessImmediate((Failed == 0U) ? 0U : FirstError);
    }

    // Role 1 & 2: Hardware-isolated child processes
    if (!g_IpcRing.OpenOrCreate("Step18IpcRing", false))
    {
        OsAPI::TerminateProcessImmediate(2);
    }

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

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
