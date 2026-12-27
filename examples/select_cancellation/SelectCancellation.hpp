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
// Architectural Layer: Multi-Channel Select & Timeout Cancellation Declarations
// Purpose: Defines heterogeneous CancelSignal, TelemetrySample, and AuditEvent payloads for ChannelSelect::WaitAny.

#ifndef SELECT_CANCELLATION_HPP
#define SELECT_CANCELLATION_HPP

#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

// Urgent cancellation and timeout broadcast token sent on Channel 0
struct CancelSignal
{
    uint32_t ReasonCode; // Numeric reason code identifying why cancellation was triggered
    uint32_t ElapsedMs;  // Elapsed wall-clock duration in milliseconds
};

// Sensor reading payload streamed across TelemetryChannel in SelectCancellation
struct TelemetrySample
{
    uint32_t SensorId;     // Numeric ID of the sensor producer that emitted this sample
    uint64_t ReadingValue; // Monotonic sensor measurement sequence value
};

// Periodic audit heartbeat payload sent across AuditChannel in SelectCancellation
struct AuditEvent
{
    uint32_t EventCode; // Audit event category code (200 = periodic heartbeat)
    uint32_t Sequence;  // Per-slot atomic Vyukov sequence number synchronizing producers and consumers
};

// Task argument block for high-frequency sensor telemetry producers
struct TelemetryProducerArgs
{
    uint32_t                         SensorId;      // Numeric ID assigned to this TelemetryProducerRoutine task
    volatile uint32_t*               CancelFlag;    // Pointer to shared atomic cancellation flag polled by producer
    TaskChannel<TelemetrySample, 8>* TelemetryChan; // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
};

// Task argument block for periodic audit heartbeat producers
struct AuditProducerArgs
{
    volatile uint32_t*          CancelFlag; // Pointer to shared atomic cancellation flag polled by audit producer
    TaskChannel<AuditEvent, 4>* AuditChan;  // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
};

// Task argument block for multi-channel ChannelSelect::WaitAny consumers
struct SelectConsumerArgs
{
    uint32_t                         ConsumerId;        // Numeric ID assigned to this SelectMultiplexerRoutine consumer
    TaskChannel<CancelSignal, 4>*    CancelChan;        // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
    TaskChannel<TelemetrySample, 8>* TelemetryChan;     // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
    TaskChannel<AuditEvent, 4>*      AuditChan;         // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
    TaskMutex*                       StatsMutex;        // Cooperative atomic CAS mutex parking contended tasks without OS blocking
    uint64_t*                        OutTelemetryCount; // Shared output pointer accumulating multiplexed telemetry sample count
    uint64_t*                        OutAuditCount;     // Shared output pointer accumulating multiplexed audit event count
    uint32_t*                        OutCancelReason;   // Shared output pointer recording the cancellation reason code
};

// Task argument block for the cooperative timeout watchdog task
struct TimeoutControllerArgs
{
    uint32_t                      TimeoutUs;     // Timeout duration in microseconds before broadcasting CancelSignal
    uint32_t                      ConsumerCount; // Number of Select consumer tasks notified upon timeout expiration
    volatile uint32_t*            CancelFlag;    // Pointer to shared atomic cancellation flag set on timeout
    TaskChannel<CancelSignal, 4>* CancelChan;    // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
};

//---------------------------------
// Task entry routines executed across NUMA-pinned workers
void TelemetryProducerRoutine(void* Argument);

void AuditProducerRoutine(void* Argument);

void SelectMultiplexerRoutine(void* Argument);

void TimeoutControllerRoutine(void* Argument);

#endif
