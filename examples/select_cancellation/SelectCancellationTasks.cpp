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
// Architectural Layer: Multi-Producer & ChannelSelect Multiplexer Task Routines
// Purpose: Implements cooperative timeout broadcasting and zero-allocation multi-channel event demultiplexing.

#include "SelectCancellation.hpp"

//---------------------------------
// High-frequency producer pushing telemetry samples until cancellation is signaled
void TelemetryProducerRoutine(void* Argument)
{
    TelemetryProducerArgs* Args = static_cast<TelemetryProducerArgs*>(Argument); // Typed task entry argument structure pointer

    if (Args == nullptr || Args->TelemetryChan == nullptr || Args->CancelFlag == nullptr)
    {
        return;
    }

    uint64_t Seq = 1; // Observed slot sequence counter

    while (__atomic_load_n(Args->CancelFlag, __ATOMIC_ACQUIRE) == 0)
    {
        TelemetrySample Sample = {Args->SensorId, Seq++}; // TelemetrySample packet emitted via non-blocking TrySend

        if (!Args->TelemetryChan->TrySend(Sample))
        {
            SchedulerEngine::Safepoint();
        }

        if ((Seq & 31ULL) == 0)
        {
            SchedulerEngine::Safepoint();
        }
    }
}


//---------------------------------
// Periodic audit producer emitting events every 2 ms until cancellation
void AuditProducerRoutine(void* Argument)
{
    AuditProducerArgs* Args = static_cast<AuditProducerArgs*>(Argument); // Typed task entry argument structure pointer

    if (Args == nullptr || Args->AuditChan == nullptr || Args->CancelFlag == nullptr)
    {
        return;
    }

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    uint32_t Seq = 1; // Observed slot sequence counter

    while (__atomic_load_n(Args->CancelFlag, __ATOMIC_ACQUIRE) == 0)
    {
        AuditEvent Event = {200U, Seq++}; // Periodic AuditEvent heartbeat sent every 2 ms

        Args->AuditChan->TrySend(Event);

        if (Worker != nullptr && Worker->OwnerEngine != nullptr)
        {
            Worker->OwnerEngine->TaskSleepUs(2000);
        }
    }
}


//---------------------------------
// Multi-channel consumer racing CancelChannel (0), TelemetryChannel (1), & AuditChannel (2)
void SelectMultiplexerRoutine(void* Argument)
{
    SelectConsumerArgs* Args = static_cast<SelectConsumerArgs*>(Argument); // Typed task entry argument structure pointer

    if (Args == nullptr || Args->CancelChan == nullptr || Args->TelemetryChan == nullptr || Args->AuditChan == nullptr)
    {
        return;
    }

    IChannelSelectable* WatchedChannels[3] = {// Array of selectable channel pointers passed to WaitAny
                                              Args->CancelChan, Args->TelemetryChan, Args->AuditChan};

    uint64_t LocalTelemetry = 0;     // Per-consumer count of multiplexed telemetry samples
    uint64_t LocalAudit     = 0;     // Per-consumer count of multiplexed audit events
    uint32_t CancelReason   = 0;     // Cancellation reason code captured when Channel 0 wakes WaitAny
    bool     Cancelled      = false; // True once CancelSignal is received on Channel 0

    while (!Cancelled)
    {
        int32_t ReadyIndex = ChannelSelect::WaitAny(WatchedChannels, 3); // Zero-based Ready element index

        if (ReadyIndex == 0)
        {
            CancelSignal Sig = {}; // CancelSignal token dequeued from Channel 0

            if (Args->CancelChan->TryReceive(&Sig))
            {
                CancelReason = Sig.ReasonCode;
                Cancelled    = true;
            }
        }

        else if (ReadyIndex == 1)
        {
            TelemetrySample Sample = {}; // TelemetrySample dequeued when Channel 1 wins WaitAny

            while (Args->TelemetryChan->TryReceive(&Sample))
            {
                LocalTelemetry++;
            }
        }

        else if (ReadyIndex == 2)
        {
            AuditEvent Event = {}; // AuditEvent dequeued when Channel 2 wins WaitAny

            while (Args->AuditChan->TryReceive(&Event))
            {
                LocalAudit++;
            }
        }
        else
        {
            break;
        }
    }

    TelemetrySample ResidualSample = {}; // Buffered TelemetrySample drained after cancellation signal

    while (Args->TelemetryChan->TryReceive(&ResidualSample))
    {
        LocalTelemetry++;
    }

    AuditEvent ResidualAudit = {}; // Buffered AuditEvent drained after cancellation signal

    while (Args->AuditChan->TryReceive(&ResidualAudit))
    {
        LocalAudit++;
    }

    if (Args->StatsMutex != nullptr)
    {
        Args->StatsMutex->Lock();
        *Args->OutTelemetryCount += LocalTelemetry;
        *Args->OutAuditCount     += LocalAudit;

        if (CancelReason != 0)
        {
            *Args->OutCancelReason = CancelReason;
        }

        Args->StatsMutex->Unlock();
    }
}

//---------------------------------
// Cooperative timeout watchdog task broadcasting cancellation after TimeoutUs elapses
void TimeoutControllerRoutine(void* Argument)
{
    TimeoutControllerArgs* Args = static_cast<TimeoutControllerArgs*>(Argument); // Typed task entry argument structure pointer

    if (Args == nullptr || Args->CancelChan == nullptr || Args->CancelFlag == nullptr)
    {
        return;
    }

    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker != nullptr && Worker->OwnerEngine != nullptr)
    {
        Worker->OwnerEngine->TaskSleepUs(Args->TimeoutUs);
    }

    __atomic_store_n(Args->CancelFlag, 1U, __ATOMIC_SEQ_CST);

    for (uint32_t Index = 0; Index < Args->ConsumerCount; Index++) // Zero-based loop iteration index
    {
        CancelSignal Sig = {1U, Args->TimeoutUs / 1000U}; // CancelSignal broadcast to each Select consumer on timeout expiry

        Args->CancelChan->Send(Sig);
    }
}
