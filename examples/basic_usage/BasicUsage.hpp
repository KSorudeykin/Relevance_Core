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
// Architectural Layer: Standalone NumaCluster + TaskChannel Example Declarations
// Purpose: Defines WorkItem payloads and producer/consumer argument structs for the introductory CSP channel demo.

#ifndef BASIC_USAGE_HPP
#define BASIC_USAGE_HPP

#include "ConsoleLogger.hpp"
#include "TaskChannel.hpp"

//---------------------------------
// Message payload transferred between producer tasks and the consumer task.
// Must be trivially copyable so the lock-free Vyukov ring buffer can copy
// slots atomically without invoking heap allocations or exceptions.
struct WorkItem
{
    uint32_t ProducerId;    // Numeric ID of the producer task that emitted this WorkItem
    uint64_t SequenceValue; // Monotonic sequence payload accumulated to verify lossless transfer
};

// Task argument block configuring producer ID, item count, and target channel
struct ProducerArgs
{
    uint32_t                  ProducerId; // Numeric producer ID assigned to this ProducerTaskRoutine instance
    uint32_t                  ItemCount;  // Total number of WorkItem messages this producer will emit
    TaskChannel<WorkItem, 8>* Channel;    // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
};

// Task argument block configuring expected item count and output sum pointer
struct ConsumerArgs
{
    uint32_t                  ExpectedItems;     // Timeout or elapsed duration in milliseconds
    TaskChannel<WorkItem, 8>* Channel;           // Lock-free bounded Vyukov MPMC channel for cooperative task messaging
    uint64_t*                 OutAccumulatedSum; // Output pointer receiving the sum of all received SequenceValue fields
};

//---------------------------------
// Task entry routines executed across NUMA-pinned OS worker threads.
void ProducerTaskRoutine(void* Argument);

void ConsumerTaskRoutine(void* Argument);

#endif
