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
// Architectural Layer: SelectCancellation Example Entry Point
// Purpose: Launches 3 telemetry producers, 1 audit producer, 2 Select multiplexers, and a 25 ms timeout watchdog.

#include "EntryPoint.hpp"
#include "SelectCancellation.hpp"

extern "C" void __main();

namespace
{
constexpr uint32_t kTelemetryProducers = 3;     // Number of concurrent high-frequency sensor telemetry producers (3)
constexpr uint32_t kSelectConsumers    = 2;     // Number of ChannelSelect::WaitAny multiplexer consumer tasks (2)
constexpr uint32_t kCancelTimeoutUs    = 25000; // Cooperative timeout window (25,000 us = 25 ms) before cancellation

//---------------------------------
// Static 64-byte-aligned BSS allocations for lock-free channels, mutex, and tasks
alignas(64) NumaCluster g_Cluster; // Top-level NUMA cluster orchestrator coordinating per-node worker pools

alignas(64) TaskChannel<CancelSignal, 4> g_CancelChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskChannel<TelemetrySample, 8> g_TelemetryChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskChannel<AuditEvent, 4> g_AuditChannel; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging

alignas(64) TaskMutex g_StatsMutex; // Cooperative atomic CAS mutex parking contended tasks without OS blocking

volatile uint32_t g_CancelRequested = 0; // Atomic cancellation flag set by TimeoutControllerRoutine upon timeout expiry

TelemetryProducerArgs g_TelemetryArgs[kTelemetryProducers]; // Argument blocks for the 3 sensor telemetry producers

TaskContext g_TelemetryTasks[kTelemetryProducers]; // TaskContext blocks for the 3 sensor telemetry producers

AuditProducerArgs g_AuditArgs; // Argument block for the audit heartbeat producer

TaskContext g_AuditTask; // TaskContext block for the audit heartbeat producer

SelectConsumerArgs g_ConsumerArgs[kSelectConsumers]; // Argument block for the consumer task

TaskContext g_ConsumerTasks[kSelectConsumers]; // User-space task control block and 16 KB guard-protected stack

TimeoutControllerArgs g_TimeoutArgs; // Argument block for the cooperative timeout watchdog task

TaskContext g_TimeoutTask; // TaskContext block for the cooperative timeout watchdog task

} // namespace

//---------------------------------
// Zero-CRT Win64 Entry Point (`-Wl,-e,mainCRTStartup`)
extern "C" void __stdcall mainCRTStartup()
{
    __main();

    ConsoleLogger Logger; // Unbuffered Zero-CRT console output formatter

    Logger.Initialize();
    Logger.WriteText("=== SelectCancellation: Multi-Producer / Multi-Consumer ChannelSelect + Timeout ===\r\n");

    TriangularDiscipline Policy; // Active scheduling discipline policy instance

    g_Cluster.Initialize(4, &Policy);
    g_Cluster.StartAllNodes(4, 1000, 200);

    g_CancelChannel.Initialize();

    g_TelemetryChannel.Initialize();

    g_AuditChannel.Initialize();

    g_StatsMutex.Initialize();

    uint64_t TotalTelemetry = 0; // Total telemetry samples processed across both Select consumers
    uint64_t TotalAudit     = 0; // Total audit heartbeat events processed across both Select consumers
    uint32_t CancelReason   = 0; // Cancellation reason code received from TimeoutControllerRoutine

    for (uint32_t Index = 0; Index < kSelectConsumers; Index++) // Zero-based loop iteration index
    {
        g_ConsumerArgs[Index].ConsumerId        = Index + 1U;
        g_ConsumerArgs[Index].CancelChan        = &g_CancelChannel;
        g_ConsumerArgs[Index].TelemetryChan     = &g_TelemetryChannel;
        g_ConsumerArgs[Index].AuditChan         = &g_AuditChannel;
        g_ConsumerArgs[Index].StatsMutex        = &g_StatsMutex;
        g_ConsumerArgs[Index].OutTelemetryCount = &TotalTelemetry;
        g_ConsumerArgs[Index].OutAuditCount     = &TotalAudit;
        g_ConsumerArgs[Index].OutCancelReason   = &CancelReason;

        g_ConsumerTasks[Index].Initialize(100 + Index, 0, 0, &SelectMultiplexerRoutine, &g_ConsumerArgs[Index], 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_ConsumerTasks[Index]);
    }

    for (uint32_t Index = 0; Index < kTelemetryProducers; Index++) // Zero-based loop iteration index
    {
        g_TelemetryArgs[Index].SensorId      = Index + 1U;
        g_TelemetryArgs[Index].CancelFlag    = &g_CancelRequested;
        g_TelemetryArgs[Index].TelemetryChan = &g_TelemetryChannel;

        g_TelemetryTasks[Index].Initialize(10 + Index, 1, 0, &TelemetryProducerRoutine, &g_TelemetryArgs[Index], 32 * 1024);

        g_Cluster.SubmitTaskToNode(&g_TelemetryTasks[Index]);
    }

    g_AuditArgs.CancelFlag = &g_CancelRequested;
    g_AuditArgs.AuditChan  = &g_AuditChannel;
    g_AuditTask.Initialize(20, 1, 0, &AuditProducerRoutine, &g_AuditArgs, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_AuditTask);

    g_TimeoutArgs.TimeoutUs     = kCancelTimeoutUs;
    g_TimeoutArgs.ConsumerCount = kSelectConsumers;
    g_TimeoutArgs.CancelFlag    = &g_CancelRequested;
    g_TimeoutArgs.CancelChan    = &g_CancelChannel;
    g_TimeoutTask.Initialize(1, 0, 0, &TimeoutControllerRoutine, &g_TimeoutArgs, 32 * 1024);

    g_Cluster.SubmitTaskToNode(&g_TimeoutTask);

    while (true)
    {
        bool AllFinished = (__atomic_load_n(&g_TimeoutTask.State, __ATOMIC_ACQUIRE) ==
                            TaskState::Finished) && // True once timeout watchdog, producers, and Select consumers finish

                           (__atomic_load_n(&g_AuditTask.State, __ATOMIC_ACQUIRE) == TaskState::Finished);

        for (uint32_t Index = 0; Index < kSelectConsumers; Index++) // Zero-based loop iteration index
        {
            if (__atomic_load_n(&g_ConsumerTasks[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
            {
                AllFinished = false;
            }
        }

        for (uint32_t Index = 0; Index < kTelemetryProducers; Index++) // Zero-based loop iteration index
        {
            if (__atomic_load_n(&g_TelemetryTasks[Index].State, __ATOMIC_ACQUIRE) != TaskState::Finished)
            {
                AllFinished = false;
            }
        }

        if (AllFinished)
        {
            break;
        }

        OsAPI::SleepMilliseconds(1);
    }

    g_CancelChannel.Close();

    g_TelemetryChannel.Close();

    g_AuditChannel.Close();

    g_Cluster.StopAllNodes();

    g_TimeoutTask.Destroy();

    g_AuditTask.Destroy();

    for (uint32_t Index = 0; Index < kSelectConsumers; Index++) // Zero-based loop iteration index
    {
        g_ConsumerTasks[Index].Destroy();
    }

    for (uint32_t Index = 0; Index < kTelemetryProducers; Index++) // Zero-based loop iteration index
    {
        g_TelemetryTasks[Index].Destroy();
    }

    Logger.WriteText("Cancellation Reason Code (Expected 1 = Timeout): ");
    Logger.WriteUInt64(CancelReason);
    Logger.WriteText("\r\nTelemetry Samples Multiplexed: ");
    Logger.WriteUInt64(TotalTelemetry);
    Logger.WriteText("\r\nAudit Events Multiplexed: ");
    Logger.WriteUInt64(TotalAudit);
    Logger.WriteText("\r\n");

    bool Passed = (CancelReason == 1U && TotalTelemetry > 0 &&
                   TotalAudit > 0); // True when all verification assertions and counts match expected values

    OsAPI::TerminateProcessImmediate(Passed ? 0U : 1U);
}
