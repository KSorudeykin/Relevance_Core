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
// Architectural Layer: Scheduling Policy Algorithms
// Purpose: Implements O(1) bitmap queue push/pop operations and expanding prefix-sweep, strict-priority, and round-robin task selection.

#include "SchedulingDiscipline.hpp"

//---------------------------------
// Initializes all priority FIFO heads, tails, and ready bitmask to empty
void PriorityQueueStorage::Reset(uint32_t PriorityCount)
{
    this->ReadyBitmap   = 0;
    this->NumPriorities = (PriorityCount > 0 && PriorityCount <= OsAPI::MaxPriorities) ? PriorityCount : OsAPI::MaxPriorities;

    for (uint32_t Index = 0; Index < OsAPI::MaxPriorities; Index++) // Zero-based loop iteration index
    {
        this->Heads[Index] = nullptr;
        this->Tails[Index] = nullptr;
    }
}


//---------------------------------
// Appends a ready task to the tail of the specified priority bucket in O(1)
void PriorityQueueStorage::PushTail(TaskContext* Task)
{
    if (Task == nullptr)
    {
        return;
    }

    uint32_t Prio = Task->Priority % this->NumPriorities; // Clamped priority bucket index (0..NumPriorities-1) for Task

    Task->Next  = nullptr;
    Task->State = TaskState::Ready;

    if (this->Tails[Prio] != nullptr)
    {
        this->Tails[Prio]->Next = Task;
        this->Tails[Prio]       = Task;
    }
    else
    {
        this->Heads[Prio]  = Task;
        this->Tails[Prio]  = Task;
        this->ReadyBitmap |= (1ULL << Prio);
    }
}


//---------------------------------
// Removes and returns the head task from the specified priority bucket in O(1)
TaskContext* PriorityQueueStorage::PopHead(uint32_t PriorityIndex)
{
    if (PriorityIndex >= this->NumPriorities)
    {
        return nullptr;
    }

    TaskContext* Chosen = this->Heads[PriorityIndex]; // TaskContext selected from the priority queue

    if (Chosen == nullptr)
    {
        return nullptr;
    }

    this->Heads[PriorityIndex] = Chosen->Next;

    if (this->Heads[PriorityIndex] == nullptr)
    {
        this->Tails[PriorityIndex]  = nullptr;
        this->ReadyBitmap          &= ~(1ULL << PriorityIndex);
    }

    Chosen->Next  = nullptr;
    Chosen->State = TaskState::Running;

    return Chosen;
}


//---------------------------------
// Resets expanding prefix-sweep cursors when TriangularDiscipline is activated
void TriangularDiscipline::OnActivate(PriorityQueueStorage* Storage)
{
    (void)Storage;

    this->SweepLimit = 0;
    this->Cursor     = 0;
}


//---------------------------------
// Enqueues task into its assigned priority bucket
void TriangularDiscipline::OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task)
{
    if (Storage != nullptr && Task != nullptr)
    {
        Storage->PushTail(Task);
    }
}


//---------------------------------
// Selects next task via expanding prefix sweep ([0], [0..1], [0..2], ...) including CurrentRunningTask
TaskContext* TriangularDiscipline::SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask)
{
    if (Storage == nullptr)
    {
        return nullptr;
    }

    uint32_t TotalLevels     = Storage->NumPriorities; // Number of active priority buckets configured on Storage
    uint64_t EffectiveBitmap = Storage->ReadyBitmap;   // Working copy of ReadyBitmap filtered by triangular sweep masks

    bool HasRunningTask =
        (CurrentRunningTask != nullptr &&
         CurrentRunningTask->State == TaskState::Running); // True when CurrentRunningTask is actively in TaskState::Running

    uint32_t RunningPrio = OsAPI::MaxPriorities; // Priority bucket of CurrentRunningTask (or MaxPriorities if none)

    if (HasRunningTask)
    {
        RunningPrio      = CurrentRunningTask->Priority % TotalLevels;
        EffectiveBitmap |= (1ULL << RunningPrio);
    }

    if (EffectiveBitmap == 0)
    {
        return nullptr;
    }

    uint32_t SelectedPrio = OsAPI::MaxPriorities; // Chosen priority bucket index selected by TriangularDiscipline

    for (uint32_t Attempt = 0; Attempt < TotalLevels; Attempt++) // Retry attempt index advancing SweepLimit across empty prefixes
    {
        uint64_t SweepMask = (this->SweepLimit == 63) // Bitmask enabling priority buckets 0..SweepLimit for this step
                                 ? ~0ULL
                                 : ((1ULL << (this->SweepLimit + 1)) - 1ULL);

        uint64_t RemainingMask = SweepMask & (~0ULL << this->Cursor); // Bitmask of eligible priority buckets at or above Cursor
        uint64_t Candidates    = EffectiveBitmap & RemainingMask;     // Bitmask of non-empty buckets within the active triangular prefix

        if (Candidates != 0)
        {
            SelectedPrio = static_cast<uint32_t>(__builtin_ctzll(Candidates));

            if (SelectedPrio < this->SweepLimit)
            {
                this->Cursor = SelectedPrio + 1;
            }
            else
            {
                this->Cursor     = 0;
                this->SweepLimit = (this->SweepLimit + 1 < TotalLevels) ? (this->SweepLimit + 1) : 0;
            }

            break;
        }

        this->Cursor     = 0;
        this->SweepLimit = (this->SweepLimit + 1 < TotalLevels) ? (this->SweepLimit + 1) : 0;
    }

    if (SelectedPrio >= TotalLevels)
    {
        return nullptr;
    }

    if (Storage->Heads[SelectedPrio] != nullptr)
    {
        return Storage->PopHead(SelectedPrio);
    }

    if (HasRunningTask && SelectedPrio == RunningPrio)
    {
        return CurrentRunningTask;
    }

    return nullptr;
}


//---------------------------------
// Prepares StrictPriorityDiscipline on activation
void StrictPriorityDiscipline::OnActivate(PriorityQueueStorage* Storage)
{
    (void)Storage;
}


//---------------------------------
// Enqueues task into its assigned priority bucket
void StrictPriorityDiscipline::OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task)
{
    if (Storage != nullptr && Task != nullptr)
    {
        Storage->PushTail(Task);
    }
}


//---------------------------------
// Always runs highest-priority task; keeps CurrentRunningTask if no higher/equal task awaits
TaskContext* StrictPriorityDiscipline::SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask)
{
    if (Storage == nullptr)
    {
        return nullptr;
    }

    bool HasRunningTask =
        (CurrentRunningTask != nullptr &&
         CurrentRunningTask->State == TaskState::Running); // True when CurrentRunningTask is actively in TaskState::Running

    uint32_t RunningPrio = HasRunningTask ? (CurrentRunningTask->Priority % Storage->NumPriorities)
                                          : OsAPI::MaxPriorities; // Normalized priority bucket of CurrentRunningTask (or MaxPriorities)

    if (Storage->ReadyBitmap == 0)
    {
        return HasRunningTask ? CurrentRunningTask : nullptr;
    }

    uint32_t HighestQueuedPrio =
        static_cast<uint32_t>(__builtin_ctzll(Storage->ReadyBitmap)); // Lowest-index non-empty priority bucket in ReadyBitmap

    if (HasRunningTask && RunningPrio < HighestQueuedPrio)
    {
        return CurrentRunningTask;
    }

    return Storage->PopHead(HighestQueuedPrio);
}


//---------------------------------
// Resets bucket rotation cursor when RoundRobinDiscipline is activated
void RoundRobinDiscipline::OnActivate(PriorityQueueStorage* Storage)
{
    (void)Storage;

    this->NextBucketCursor = 0;
}


//---------------------------------
// Enqueues task into its assigned priority bucket
void RoundRobinDiscipline::OnEnqueue(PriorityQueueStorage* Storage, TaskContext* Task)
{
    if (Storage != nullptr && Task != nullptr)
    {
        Storage->PushTail(Task);
    }
}


//---------------------------------
// Rotates equally across all active priority buckets including CurrentRunningTask
TaskContext* RoundRobinDiscipline::SelectNext(PriorityQueueStorage* Storage, TaskContext* CurrentRunningTask)
{
    if (Storage == nullptr)
    {
        return nullptr;
    }

    uint32_t TotalLevels     = Storage->NumPriorities; // Number of active priority buckets configured on Storage
    uint64_t EffectiveBitmap = Storage->ReadyBitmap;   // Working copy of ReadyBitmap scanned in round-robin rotation

    bool HasRunningTask =
        (CurrentRunningTask != nullptr &&
         CurrentRunningTask->State == TaskState::Running); // True when CurrentRunningTask is actively in TaskState::Running

    uint32_t RunningPrio = OsAPI::MaxPriorities; // Normalized priority bucket of CurrentRunningTask (or MaxPriorities)

    if (HasRunningTask)
    {
        RunningPrio      = CurrentRunningTask->Priority % TotalLevels;
        EffectiveBitmap |= (1ULL << RunningPrio);
    }

    if (EffectiveBitmap == 0)
    {
        return nullptr;
    }

    uint64_t UpperMask =
        EffectiveBitmap & (~0ULL << this->NextBucketCursor); // Bitmask of active priority buckets at or above NextBucketCursor

    uint32_t ChosenPrio = 0; // Selected priority bucket index returned by RoundRobinDiscipline

    if (UpperMask != 0)
    {
        ChosenPrio = static_cast<uint32_t>(__builtin_ctzll(UpperMask));
    }
    else
    {
        ChosenPrio = static_cast<uint32_t>(__builtin_ctzll(EffectiveBitmap));
    }

    this->NextBucketCursor = (ChosenPrio + 1 < TotalLevels) ? (ChosenPrio + 1) : 0;

    if (Storage->Heads[ChosenPrio] != nullptr)
    {
        return Storage->PopHead(ChosenPrio);
    }

    if (HasRunningTask && ChosenPrio == RunningPrio)
    {
        return CurrentRunningTask;
    }

    return nullptr;
}
