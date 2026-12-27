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
// Architectural Layer: Standalone NumaCluster + TaskChannel Example Implementation
// Purpose: Demonstrates concurrent producers and a consumer summing 1,000 typed messages over a lock-free TaskChannel.

#include "EntryPoint.hpp"
#include "BasicUsage.hpp"

extern "C" void __main();

namespace
{
alignas(64) NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) TaskChannel<WorkItem, 8> g_WorkChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

ProducerArgs g_ProducerArgs[2]; // Argument blocks for the two producer tasks

TaskContext g_ProducerTasks[2]; // TaskContext control blocks for Phase 1 benchmark producer tasks

ConsumerArgs g_ConsumerArgs; // Argument block for the consumer task

TaskContext g_ConsumerTask; // TaskContext block for the consumer task

} // namespace

//---------------------------------
// Emits sequential WorkItem packets into the shared TaskChannel and polls Safepoints
void ProducerTaskRoutine(void* Argument)
{
    ProducerArgs* Args = static_cast<ProducerArgs*>(Argument); // Typed task entry argument structure pointer

    if (Args == nullptr || Args->Channel == nullptr)
    {
        return;
    }

    for (uint32_t Step = 1; Step <= Args->ItemCount; Step++) // Current simulation or iteration step index
    {
        WorkItem Item = {Args->ProducerId, static_cast<uint64_t>(Step)}; // Dequeued or constructed message item

        if (!Args->Channel->Send(Item))
        {
            break;
        }

        if ((Step & 63U) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }
}


//---------------------------------
// Receives WorkItem packets from the TaskChannel and accumulates their sequence values
void ConsumerTaskRoutine(void* Argument)
{
    ConsumerArgs* Args = static_cast<ConsumerArgs*>(Argument); // Typed task entry argument structure pointer

    if (Args == nullptr || Args->Channel == nullptr || Args->OutAccumulatedSum == nullptr)
    {
        return;
    }

    uint64_t LocalSum = 0; // Thread/task-local accumulated sum

    for (uint32_t Received = 0; Received < Args->ExpectedItems;
         Received++) // Count of WorkItem messages received by ConsumerTaskRoutine so far
    {
        WorkItem Item = {}; // Dequeued or constructed message item

        if (!Args->Channel->Receive(&Item))
        {
            break;
        }

        LocalSum += Item.SequenceValue;
    }

    *Args->OutAccumulatedSum = LocalSum;
}


//---------------------------------
// Zero-CRT process entry point bootstrapping globals, logger, and cluster execution
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();
    Logger.WriteText("=== BasicUsage: Cross-Platform NumaCluster + TaskChannel Example ===\r\n");

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(2, 1000, 200);

    g_WorkChannel.Initialize();

    constexpr uint32_t kItemsPerProducer = 500; // Number of sequential WorkItem packets emitted by each producer task
    uint64_t           AccumulatedSum    = 0;   // Total sum accumulated across all received items

    g_ConsumerArgs.ExpectedItems     = kItemsPerProducer * 2U;
    g_ConsumerArgs.Channel           = &g_WorkChannel;
    g_ConsumerArgs.OutAccumulatedSum = &AccumulatedSum;

    g_ConsumerTask.Initialize(10, 0, 0, &ConsumerTaskRoutine, &g_ConsumerArgs, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_ConsumerTask);

    for (uint32_t Index = 0; Index < 2; Index++) // Zero-based loop iteration index
    {
        g_ProducerArgs[Index].ProducerId = Index + 1U;
        g_ProducerArgs[Index].ItemCount  = kItemsPerProducer;
        g_ProducerArgs[Index].Channel    = &g_WorkChannel;

        g_ProducerTasks[Index].Initialize(Index + 1U, 1, 0, &ProducerTaskRoutine, &g_ProducerArgs[Index], 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_ProducerTasks[Index]);
    }

    while (__atomic_load_n(&g_ConsumerTask.State, __ATOMIC_ACQUIRE) != TaskState::Finished)
    {
        OsAPI::SleepMilliseconds(1);
    }

    g_WorkChannel.Close();

    g_Cluster.StopAllNodes();

    g_ConsumerTask.Destroy();

    g_ProducerTasks[0].Destroy();
    g_ProducerTasks[1].Destroy();

    uint64_t ExpectedSum = 2ULL * ((static_cast<uint64_t>(kItemsPerProducer) * (kItemsPerProducer + 1ULL)) /
                                   2ULL); // Analytical expected sequence sum verified at completion

    Logger.WriteText("Accumulated Sum (Expected ");
    Logger.WriteUInt64(ExpectedSum);
    Logger.WriteText("): ");
    Logger.WriteUInt64(AccumulatedSum);
    Logger.WriteText("\r\n");

    OsAPI::TerminateProcessImmediate((AccumulatedSum == ExpectedSum) ? 0U : 1U);
}
