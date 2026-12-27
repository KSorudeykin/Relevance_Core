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
// Architectural Layer: Benchmark Task Payload & Routine Interfaces
// Purpose: Declares data packets, control commands, C++ exception migration payloads, and safepoint spin routines.

#ifndef CHANNEL_BENCHMARK_HPP
#define CHANNEL_BENCHMARK_HPP

#include "NumaCluster.hpp"
#include "TaskChannel.hpp"

// Urgent control-plane command sent over ControlChannel (index 0) in benchmarks
struct ControlCommand
{
    uint32_t CommandCode; // Control command opcode (100 = heartbeat, 999 = shutdown)
    uint32_t Parameter;   // Command sequence number or target consumer index
};

// High-throughput sequence packet streamed over DataChannel (index 1) in benchmarks
struct DataPacket
{
    uint32_t ProducerId;    // Identifier of the emitting DataChannel producer task
    uint64_t SequenceValue; // Monotonic sequence value summed to verify zero packet loss
};

// Custom C++ exception object thrown and rethrown across work-stealing cores
struct TaskDomainException
{
    uint32_t ErrorCode;    // Domain error code carried inside thrown TaskDomainException
    uint32_t OriginTaskId; // Originating task ID verified after cross-core exception rethrow
};

// Configuration payload for DataChannel benchmark producer tasks
struct DataProducerPayload
{
    uint32_t                    ProducerId;    // Numeric producer ID assigned to this task
    uint64_t                    MessageCount;  // Total number of DataPacket messages to emit
    uint64_t                    SleepInterval; // Optional cooperative TaskSleepUs interval between sends
    TaskChannel<DataPacket, 8>* DataChan;      // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
};

// Configuration payload for the benchmark control-channel supervisor task
struct ControlSupervisorPayload
{
    TaskChannel<ControlCommand, 4>* ControlChan;      // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
    TaskContext*                    ProducerTasks;    // Pointer to user-space task control block and guarded stack
    uint32_t                        ProducerCount;    // Number of producer tasks monitored by the supervisor
    uint32_t                        MultiplexerCount; // Number of multiplexer consumer tasks to shut down
    uint32_t                        HeartbeatCount;   // Number of periodic control heartbeats to send
};

// Configuration payload for ChannelSelect::WaitAny multiplexer benchmark consumers
struct MultiplexerPayload
{
    uint32_t                        MultiplexerId;        // Numeric consumer ID assigned to this multiplexer task
    TaskChannel<ControlCommand, 4>* ControlChan;          // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
    TaskChannel<DataPacket, 8>*     DataChan;             // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
    TaskMutex*                      StatsMutex;           // Cooperative atomic CAS mutex parking contended tasks without OS blocking
    uint64_t*                       TotalControlCommands; // Shared output pointer accumulating control command count
    uint64_t*                       TotalDataMessages;    // Shared output pointer accumulating data message count
    uint64_t*                       TotalDataSum;         // Shared output pointer accumulating data sequence sum
};

// Payload tracking verified cross-core C++ exception rethrows per task
struct ExceptionTestPayload
{
    uint32_t           TaskId;          // Caller-assigned numeric identifier for diagnostics and debugging
    volatile uint32_t* VerifiedCounter; // Shared atomic counter incremented upon verified exception rethrow
};

// Payload configuring iteration count and completion counter for safepoint spin loops
struct TightLoopPayload
{
    uint64_t           SpinIterations;   // Number of safepoint-polled loop iterations to execute
    volatile uint32_t* CompletedCounter; // Shared atomic counter incremented upon loop completion
};

//---------------------------------
// Benchmark task entry routines executed across NUMA-pinned workers
void DataProducerRoutine(void* Argument);

void ControlSupervisorRoutine(void* Argument);

void MultiplexerConsumerRoutine(void* Argument);

void ExceptionMigrationRoutine(void* Argument);

void UninstrumentedTightLoopRoutine(void* Argument);

#endif
