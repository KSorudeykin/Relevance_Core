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
// Architectural Layer: Pluggable Scheduling Policy Interface & Built-In Disciplines
// Purpose: Separates O(1) 64-bit bitmap PriorityQueueStorage from runtime-swappable Triangular, StrictPriority, and RoundRobin selection policies.

#ifndef SCHEDULING_DISCIPLINE_HPP
#define SCHEDULING_DISCIPLINE_HPP

#include "TaskAndWorker.hpp"

// O(1) 64-bit ready bitmap and per-priority FIFO linked-list storage
struct PriorityQueueStorage
{
    uint64_t     ReadyBitmap;                 // 64-bit bitmask where bit P is 1 whenever priority bucket P is non-empty
    TaskContext* Heads[OsAPI::MaxPriorities]; // Per-priority FIFO queue head pointers
    TaskContext* Tails[OsAPI::MaxPriorities]; // Per-priority FIFO queue tail pointers
    uint32_t     NumPriorities;               // Active number of priority buckets (1..16)

    void Reset(uint32_t PriorityCount);

    void PushTail(TaskContext* Task);

    TaskContext* PopHead(uint32_t PriorityIndex);
};

// Abstract policy interface for runtime-swappable task selection algorithms
class ISchedulingDiscipline
{
protected:
    ~ISchedulingDiscipline() = default; // default component field

public:
    virtual void         OnActivate(PriorityQueueStorage* Storage)                                  = 0;
    virtual void         OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task)                = 0;
    virtual TaskContext* SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask) = 0;
};

// Starvation-free expanding prefix-sweep discipline ([0], [0..1], [0..2], ...)
class TriangularDiscipline : public ISchedulingDiscipline
{
private:
    uint32_t SweepLimit; // Current upper priority bound (0..NumPriorities-1) of prefix sweep
    uint32_t Cursor;     // Current priority bucket cursor inside the active triangular prefix

public:
    virtual void OnActivate(PriorityQueueStorage* Storage) override;

    virtual void OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task) override;

    virtual TaskContext* SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask) override;
};

// Preemptive fixed-priority discipline always selecting lowest priority index first
class StrictPriorityDiscipline : public ISchedulingDiscipline
{
public:
    virtual void OnActivate(PriorityQueueStorage* Storage) override;

    virtual void OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task) override;

    virtual TaskContext* SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask) override;
};

// Equal-share discipline rotating sequentially across all active priority buckets
class RoundRobinDiscipline : public ISchedulingDiscipline
{
private:
    uint32_t NextBucketCursor; // Next priority bucket index inspected in RoundRobinDiscipline

public:
    virtual void OnActivate(PriorityQueueStorage* Storage) override;

    virtual void OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task) override;

    virtual TaskContext* SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask) override;
};

#endif
