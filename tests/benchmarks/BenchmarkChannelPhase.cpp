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
// Architectural Layer: Phase 1 MPMC Channel & ChannelSelect Throughput Benchmark
// Purpose: Measures sustained message-passing throughput across 4 producers and 2 WaitAny multiplexers.

#include "BenchmarkSuite.hpp"

namespace
{
#ifdef RELEASE_BENCHMARK

constexpr uint32_t kProducerCount     = 4;        // Number of concurrent DataChannel producer tasks in Release builds
constexpr uint32_t kMultiplexerCount  = 2;        // Number of ChannelSelect multiplexer consumer tasks in Release builds
constexpr uint64_t kMsgsPerProducer   = 25000ULL; // Packets emitted per producer in Release builds (100,000 total)
constexpr uint64_t kProdSleepInterval = 0ULL;     // Sleep interval between producer sends in Release builds (0 = full speed)
constexpr uint32_t kHeartbeatCount    = 4;        // Control-plane heartbeats sent before shutdown in Release builds

#else

constexpr uint32_t kProducerCount     = 4;       // Number of concurrent DataChannel producer tasks in Debug builds
constexpr uint32_t kMultiplexerCount  = 2;       // Number of ChannelSelect multiplexer consumer tasks in Debug builds
constexpr uint64_t kMsgsPerProducer   = 1000ULL; // Packets emitted per producer in Debug builds (4,000 total)
constexpr uint64_t kProdSleepInterval = 250ULL;  // Cooperative TaskSleepUs cadence (250 us) per producer in Debug builds
constexpr uint32_t kHeartbeatCount    = 4;       // Control-plane heartbeats sent before shutdown in Debug builds

#endif

alignas(64) TaskChannel<ControlCommand, 4> g_ControlChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskChannel<DataPacket, 8> g_DataChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskMutex g_StatsMutex; // Cooperative atomic CAS mutex parking contended tasks without OS blocking

DataProducerPayload g_Producers[kProducerCount]; // Argument payloads for Phase 1 benchmark producer tasks

TaskContext g_ProducerTasks[kProducerCount]; // TaskContext control blocks for Phase 1 benchmark producer tasks

MultiplexerPayload g_Multiplexers[kMultiplexerCount]; // Argument payloads for Phase 1 ChannelSelect::WaitAny multiplexer consumers

TaskContext g_MultiplexerTasks[kMultiplexerCount]; // TaskContext control blocks for Phase 1 multiplexer consumer tasks

ControlSupervisorPayload g_SupervisorPayload; // Argument payload for the Phase 1 control-channel supervisor task

TaskContext g_SupervisorTask; // TaskContext control block for the Phase 1 supervisor task

} // namespace

//---------------------------------
// Phase 1: Isolated lock-free MPMC channel and ChannelSelect::WaitAny benchmark
ChannelPhaseMetrics BenchmarkSuite::RunChannelThroughputPhase(NumaCluster* Cluster)
{
    ChannelPhaseMetrics Metrics = {}; // Aggregated Phase 1 throughput, packet count, and sum result struct

    if (Cluster == nullptr)
    {
        return Metrics;
    }

    uint32_t ActiveNodes = Cluster->GetActiveNodeCount(); // Number of active populated NUMA nodes in the cluster

    g_ControlChannel.Initialize();

    g_DataChannel.Initialize();

    g_StatsMutex.Initialize();

    uint64_t TotalControlCommands = 0; // Shared accumulator for total control commands processed across consumers
    uint64_t TotalDataMessages    = 0; // Shared accumulator for total data packets processed across consumers
    uint64_t TotalDataSum         = 0; // Shared arithmetic sum of all data packet sequence values
    uint64_t StartUs              = OsAPI::GetMonotonicMicroseconds(); // Monotonic start timestamp in microseconds

    for (uint32_t Index = 0; Index < kMultiplexerCount; Index++) // Zero-based loop iteration index
    {
        uint8_t NodeId = static_cast<uint8_t>(Index % ActiveNodes); // Target physical NUMA node ID assigned via modulo routing

        g_Multiplexers[Index].MultiplexerId        = Index + 1;
        g_Multiplexers[Index].ControlChan          = &g_ControlChannel;
        g_Multiplexers[Index].DataChan             = &g_DataChannel;
        g_Multiplexers[Index].StatsMutex           = &g_StatsMutex;
        g_Multiplexers[Index].TotalControlCommands = &TotalControlCommands;
        g_Multiplexers[Index].TotalDataMessages    = &TotalDataMessages;
        g_Multiplexers[Index].TotalDataSum         = &TotalDataSum;

        g_MultiplexerTasks[Index].Initialize(100 + Index, 0, NodeId, &MultiplexerConsumerRoutine, &g_Multiplexers[Index], 64 * 1024);

        Cluster->SubmitTaskToNode(&g_MultiplexerTasks[Index]);
    }

    for (uint32_t Index = 0; Index < kProducerCount; Index++) // Zero-based loop iteration index
    {
        uint8_t NodeId = static_cast<uint8_t>(Index % ActiveNodes); // Target physical NUMA node ID assigned via modulo routing

        g_Producers[Index].ProducerId    = Index + 1;
        g_Producers[Index].MessageCount  = kMsgsPerProducer;
        g_Producers[Index].SleepInterval = kProdSleepInterval;
        g_Producers[Index].DataChan      = &g_DataChannel;

        g_ProducerTasks[Index].Initialize(Index + 1, 1, NodeId, &DataProducerRoutine, &g_Producers[Index], 64 * 1024);

        Cluster->SubmitTaskToNode(&g_ProducerTasks[Index]);
    }

    g_SupervisorPayload.ControlChan      = &g_ControlChannel;
    g_SupervisorPayload.ProducerTasks    = g_ProducerTasks;
    g_SupervisorPayload.ProducerCount    = kProducerCount;
    g_SupervisorPayload.MultiplexerCount = kMultiplexerCount;
    g_SupervisorPayload.HeartbeatCount   = kHeartbeatCount;

    g_SupervisorTask.Initialize(200, 0, 0, &ControlSupervisorRoutine, &g_SupervisorPayload, 64 * 1024);

    Cluster->SubmitTaskToNode(&g_SupervisorTask);

    while (true)
    {
        TaskState SupState =
            __atomic_load_n(&g_SupervisorTask.State, __ATOMIC_ACQUIRE); // Current TaskState of the Phase 1 control supervisor task

        bool AllDone = (SupState == TaskState::Finished); // True once all monitored tasks reach TaskState::Finished

        for (uint32_t Index = 0; Index < kMultiplexerCount; Index++) // Zero-based loop iteration index
        {
            if (__atomic_load_n(&g_MultiplexerTasks[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
            {
                AllDone = false;
            }
        }

        if (AllDone)
        {
            break;
        }

        OsAPI::SleepMilliseconds(1);
    }

    uint64_t EndUs = OsAPI::GetMonotonicMicroseconds(); // Monotonic completion timestamp in microseconds

    g_ControlChannel.Close();

    g_DataChannel.Close();

    g_SupervisorTask.Destroy();

    for (uint32_t Index = 0; Index < kProducerCount; Index++) // Zero-based loop iteration index
    {
        g_ProducerTasks[Index].Destroy();
    }

    for (uint32_t Index = 0; Index < kMultiplexerCount; Index++) // Zero-based loop iteration index
    {
        g_MultiplexerTasks[Index].Destroy();
    }

    uint64_t ElapsedUs = (EndUs > StartUs) ? (EndUs - StartUs) : 1ULL; // Elapsed wall-clock duration in microseconds

    Metrics.ExpectedControl      = static_cast<uint64_t>(kHeartbeatCount) + static_cast<uint64_t>(kMultiplexerCount);
    Metrics.TotalControlCommands = TotalControlCommands;
    Metrics.ExpectedPackets      = static_cast<uint64_t>(kProducerCount) * kMsgsPerProducer;
    Metrics.TotalDataMessages    = TotalDataMessages;
    Metrics.ExpectedSum          = static_cast<uint64_t>(kProducerCount) * ((kMsgsPerProducer * (kMsgsPerProducer + 1ULL)) / 2ULL);
    Metrics.TotalDataSum         = TotalDataSum;
    Metrics.WallTimeMs           = ElapsedUs / 1000ULL;
    Metrics.MsgsPerSec           = (ElapsedUs > 0) ? ((TotalDataMessages * 1000000ULL) / ElapsedUs) : 0;

    return Metrics;
}
