// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Kirill Sorudeykin
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://apache.org
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

//---------------------------------
// Architectural Layer: Hardware MMU Process-Group Isolation Demo
// Purpose: Spawns isolated child processes under ProcessGroupManager and transfers 100 items across SharedRingChannel.

#include "EntryPoint.hpp"
#include "ConsoleLogger.hpp"
#include "ProcessGroup.hpp"
#include "SharedRingChannel.hpp"
#include "TaskChannel.hpp"

extern "C" void __main();

// Cross-process message payload transferred over SharedRingChannel in IsolatedGroups
struct IpcPacket
{
    uint32_t SourceGroupId; // Originating process group ID embedded in each cross-process packet
    uint64_t Value;         // Typed payload value
};

namespace
{
alignas(64) NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) TaskChannel<uint64_t, 8> g_LocalGroupChan; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) ProcessGroupManager g_Groups; // Supervisor managing hardware-isolated child process lifetimes

SharedRingChannel<IpcPacket, 16> g_CrossGroupPipe; // Cross-process SharedRingChannel transferring packets between isolated groups

TaskContext g_Tasks[2]; // TaskContext blocks running inside isolated child group processes

volatile uint64_t g_Group2Sum = 0; // Accumulated packet sum verified inside isolated Group 2

//---------------------------------
// Generates sequence numbers 1..100 inside isolated Group 1 and sends them to the IPC bridge
void Group1LocalWorker(void*)
{
    for (uint64_t i = 1; i <= 100ULL; i++) // Grid column or primary loop iteration index
    {
        g_LocalGroupChan.Send(i);

        SchedulerEngine::Safepoint();
    }

    g_LocalGroupChan.Close();
}

//---------------------------------
// Forwards items from Group 1 intra-process channel into the cross-process SharedRingChannel
void Group1BridgeSender(void*)
{
    uint64_t Val = 0; // Dequeued scalar value

    while (g_LocalGroupChan.Receive(&Val))
    {
        IpcPacket Pkt = {1U, Val}; // Cross-process IPC packet payload

        g_CrossGroupPipe.Send(Pkt);
    }

    g_CrossGroupPipe.Close();
}

//---------------------------------
// Receives packets from Group 1 inside isolated Group 2 and verifies the accumulated sum
void Group2BridgeReceiver(void*)
{
    IpcPacket Pkt = {}; // Cross-process IPC packet payload

    uint64_t Sum = 0; // Running accumulated sum

    while (g_CrossGroupPipe.Receive(&Pkt))
    {
        Sum += Pkt.Value;
    }

    __atomic_store_n(&g_Group2Sum, Sum, __ATOMIC_RELEASE);
}
} // namespace

//---------------------------------
// Zero-CRT process entry point bootstrapping globals, logger, and cluster execution
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();

    uint32_t GroupId = ProcessGroupManager::ParseCurrentGroupId(); // Parsed child process group identifier (0 = parent supervisor)

    Logger.WriteText("[Boot] GroupId = ");
    Logger.WriteUInt64(GroupId);
    Logger.WriteText("\r\n");

    // =========================================================================
    // ROLE A: Parent Supervisor Process (GroupId == 0)
    // =========================================================================
    if (GroupId == 0)
    {
        Logger.WriteText("=== IsolatedGroups: Hardware MMU Process-Group Isolation Demo ===\r\n");

        if (!g_CrossGroupPipe.OpenOrCreate("ZeroCrtGroupPipe_0", true))
        {
            Logger.WriteText("ERROR: OpenOrCreate failed\r\n");

            OsAPI::TerminateProcessImmediate(1);
        }

        Logger.WriteText("Supervisor: Shared memory mapped OK.\r\n");

        if (!g_Groups.Initialize())
        {
            Logger.WriteText("ERROR: JobObject Initialize failed\r\n");

            g_CrossGroupPipe.Destroy();

            OsAPI::TerminateProcessImmediate(1);
        }

        Logger.WriteText("Supervisor: Spawning Group 1 and Group 2...\r\n");

        if (!g_Groups.SpawnGroup(1, "ZeroCrtGroupPipe_0") || !g_Groups.SpawnGroup(2, "ZeroCrtGroupPipe_0"))
        {
            Logger.WriteText("ERROR: SpawnGroup failed\r\n");

            g_Groups.Destroy();

            g_CrossGroupPipe.Destroy();

            OsAPI::TerminateProcessImmediate(1);
        }

        Logger.WriteText("Supervisor: Waiting for isolated groups...\r\n");

        uint32_t FirstFailureCode = 0;                                     // First non-zero exit code returned by a child group
        uint32_t FailedGroups = g_Groups.WaitAllGroups(&FirstFailureCode); // Count of isolated child process groups reporting non-zero exit

        g_Groups.Destroy();

        g_CrossGroupPipe.Destroy();

        Logger.WriteText("Supervisor: All isolated groups finished! Failed groups = ");
        Logger.WriteUInt64(FailedGroups);
        Logger.WriteText("\r\n");

        OsAPI::TerminateProcessImmediate((FailedGroups == 0U) ? 0U : FirstFailureCode);
    }

    // =========================================================================
    // ROLE B: Hardware-Isolated Child Group Process (GroupId == 1 or 2)
    // =========================================================================
    if (!g_CrossGroupPipe.OpenOrCreate("ZeroCrtGroupPipe_0", false))
    {
        Logger.WriteText("  [Child] ERROR: OpenOrCreate failed\r\n");

        OsAPI::TerminateProcessImmediate(2);
    }

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 1000, 200);

    if (GroupId == 1U)
    {
        Logger.WriteText("  [Group 1 Process] Started.\r\n");

        g_LocalGroupChan.Initialize();

        g_Tasks[0].Initialize(1, 0, 0, &Group1LocalWorker, nullptr, 32 * 1024);
        g_Tasks[1].Initialize(2, 0, 0, &Group1BridgeSender, nullptr, 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_Tasks[0]);
        g_Cluster.SubmitTaskToNode(&g_Tasks[1]);

        while (__atomic_load_n(&g_Tasks[0].State, __ATOMIC_ACQUIRE) != TaskState::Finished || __atomic_load_n(&g_Tasks[1].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }

        g_Cluster.StopAllNodes();

        g_Tasks[0].Destroy();
        g_Tasks[1].Destroy();

        g_CrossGroupPipe.Destroy();

        Logger.WriteText("  [Group 1 Process] Sent 100 items across process boundary.\r\n");

        OsAPI::TerminateProcessImmediate(0);
    }

    else if (GroupId == 2U)
    {
        Logger.WriteText("  [Group 2 Process] Started.\r\n");

        g_Tasks[0].Initialize(1, 0, 0, &Group2BridgeReceiver, nullptr, 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_Tasks[0]);

        while (__atomic_load_n(&g_Tasks[0].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
        {
            OsAPI::SleepMilliseconds(1);
        }

        g_Cluster.StopAllNodes();

        g_Tasks[0].Destroy();

        g_CrossGroupPipe.Destroy();

        Logger.WriteText("  [Group 2 Process] Received isolated sum (Expected 5050) = ");
        Logger.WriteUInt64(g_Group2Sum);
        Logger.WriteText("\r\n");

        OsAPI::TerminateProcessImmediate((g_Group2Sum == 5050ULL) ? 0U : 3U);
    }

    OsAPI::TerminateProcessImmediate(4);
}
