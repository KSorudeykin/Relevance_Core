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
// Architectural Layer: Cross-Process Shared-Memory Vyukov MPMC Ring Channel
// Purpose: Maps a pointer-free lock-free ring buffer across isolated processes via OS shared memory.

#ifndef SHARED_RING_CHANNEL_HPP
#define SHARED_RING_CHANNEL_HPP

#include "SchedulerEngine.hpp"

// Cross-process lock-free Vyukov MPMC ring channel mapped over OS shared memory
template <typename ItemType, uint32_t Capacity> class SharedRingChannel
{
    static_assert((Capacity >= 2) && ((Capacity & (Capacity - 1)) == 0), "SharedRingChannel Capacity must be a power of 2 >= 2");

private:
    static constexpr uint64_t kReadyMagic = 0x49504352494E4731ULL; // 64-bit magic cookie (IPCRING1) signaling shared layout initialization

    // Cache-line-aligned Vyukov MPMC ring slot pairing atomic sequence with payload
    struct alignas(64) SharedSlot
    {
        volatile uint64_t Sequence; // Per-slot atomic Vyukov sequence number synchronizing producers and consumers

        ItemType Data; // Stored message payload inside the ring buffer slot
    };

    // Cross-process shared-memory layout housing magic header, head/tail cursors, and slots
    struct alignas(64) SharedLayout
    {
        volatile uint64_t Magic;       // Atomic initialization flag set to kReadyMagic once slots are ready
        volatile uint32_t Closed;      // Atomic flag indicating the channel has been closed to further sends
        uint32_t          ReservedPad; // Explicit structure padding preserving 64-byte cache-line alignment

        alignas(64) volatile uint64_t Head; // Cache-line-aligned atomic consumer dequeue cursor in shared memory
        alignas(64) volatile uint64_t Tail; // Cache-line-aligned atomic producer enqueue cursor in shared memory

        SharedSlot Slots[Capacity]; // Power-of-2 ring buffer array of sequence-numbered Vyukov slots
    };

    OsAPI::SharedMemoryRegion Region; // OS shared-memory mapping handle and view descriptor
    SharedLayout*             View;   // Typed pointer to the mapped SharedLayout header and ring slots

public:
    //---------------------------------
    // Maps a named cross-process Vyukov MPMC shared-memory ring buffer and initializes slot sequences
    bool OpenOrCreate(const char* MappingName, bool InitializeFresh)
    {
        this->Region = {};
        this->View   = nullptr;

        if (!OsAPI::OpenOrCreateSharedMemory(MappingName, sizeof(SharedLayout), &this->Region))
        {
            return false;
        }

        this->View = static_cast<SharedLayout*>(this->Region.MappedView);

        if (InitializeFresh)
        {
            this->View->Closed = 0;
            this->View->Head   = 0;
            this->View->Tail   = 0;

            for (uint32_t Index = 0; Index < Capacity; Index++) // Zero-based loop iteration index
            {
                this->View->Slots[Index].Sequence = static_cast<uint64_t>(Index);
            }

            __atomic_store_n(&this->View->Magic, kReadyMagic, __ATOMIC_SEQ_CST);
        }
        else
        {
            uint32_t Waits = 0; // Spin count waiting for creator process to publish kReadyMagic

            while (__atomic_load_n(&this->View->Magic, __ATOMIC_ACQUIRE) != kReadyMagic)
            {
                if (++Waits > 3000U)
                {
                    return false;
                }

                OsAPI::SleepMilliseconds(1);
            }
        }

        return true;
    }

    //---------------------------------
    // Closes the channel or ring endpoint and signals peer waiters to drain and exit
    void Close()
    {
        if (this->View != nullptr)
        {
            __atomic_store_n(&this->View->Closed, 1U, __ATOMIC_SEQ_CST);
        }
    }

    //---------------------------------
    // Tears down zero-syscall network rings, closes peer sockets, and releases OS handles
    void Destroy(const char* UnlinkNameOrNull = nullptr)
    {
        OsAPI::CloseSharedMemory(&this->Region, UnlinkNameOrNull);
        this->View = nullptr;
    }

    //---------------------------------
    // Attempts a non-blocking lock-free enqueue into the ring buffer, returning false if full or closed
    bool TrySend(const ItemType& Value)
    {
        if (this->View == nullptr || __atomic_load_n(&this->View->Closed, __ATOMIC_ACQUIRE) != 0)
        {
            return false;
        }

        SharedSlot* Slot = nullptr; // Target Vyukov ring buffer slot pointer

        uint64_t Pos = __atomic_load_n(&this->View->Tail, __ATOMIC_RELAXED); // Monotonic 64-bit ring-buffer slot sequence position

        while (true)
        {
            if (__atomic_load_n(&this->View->Closed, __ATOMIC_ACQUIRE) != 0)
            {
                return false;
            }

            Slot = &this->View->Slots[Pos & (Capacity - 1U)];

            uint64_t Seq = __atomic_load_n(&Slot->Sequence, __ATOMIC_ACQUIRE); // Per-slot Vyukov atomic sequence stamp

            int64_t Dif =
                static_cast<int64_t>(Seq) - static_cast<int64_t>(Pos); // Signed difference between slot sequence stamp and cursor position

            if (Dif == 0)
            {
                if (__atomic_compare_exchange_n(&this->View->Tail, &Pos, Pos + 1ULL, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
                {
                    break;
                }
            }

            else if (Dif < 0)
            {
                return false;
            }
            else
            {
                Pos = __atomic_load_n(&this->View->Tail, __ATOMIC_RELAXED);
            }
        }

        Slot->Data = Value;
        __atomic_store_n(&Slot->Sequence, Pos + 1ULL, __ATOMIC_RELEASE);

        return true;
    }

    //---------------------------------
    // Sends a typed item across the channel, parking or polling cooperatively until accepted
    bool Send(const ItemType& Value)
    {
        uint32_t Spins = 0; // Spin counter throttling cooperative TaskSleepUs backoff on full ring

        while (true)
        {
            if (this->TrySend(Value))
            {
                return true;
            }

            if (this->View == nullptr || __atomic_load_n(&this->View->Closed, __ATOMIC_ACQUIRE) != 0)
            {
                return false;
            }

            SchedulerEngine::Safepoint();

            if (++Spins > 256U)
            {
                OsAPI::YieldHardwareThread();
            }
        }
    }

    //---------------------------------
    // Attempts a non-blocking lock-free dequeue from the ring buffer, returning false if empty
    bool TryReceive(ItemType* OutValue)
    {
        if (this->View == nullptr || OutValue == nullptr)
        {
            return false;
        }

        SharedSlot* Slot = nullptr; // Target Vyukov ring buffer slot pointer

        uint64_t Pos = __atomic_load_n(&this->View->Head, __ATOMIC_RELAXED); // Monotonic 64-bit ring-buffer slot sequence position

        while (true)
        {
            Slot = &this->View->Slots[Pos & (Capacity - 1U)];

            uint64_t Seq = __atomic_load_n(&Slot->Sequence, __ATOMIC_ACQUIRE); // Per-slot Vyukov atomic sequence stamp

            int64_t Dif = static_cast<int64_t>(Seq) -
                          static_cast<int64_t>(Pos + 1ULL); // Signed difference between slot sequence stamp and cursor position

            if (Dif == 0)
            {
                if (__atomic_compare_exchange_n(&this->View->Head, &Pos, Pos + 1ULL, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
                {
                    break;
                }
            }

            else if (Dif < 0)
            {
                return false;
            }
            else
            {
                Pos = __atomic_load_n(&this->View->Head, __ATOMIC_RELAXED);
            }
        }

        *OutValue = Slot->Data; // Dequeued item payload copied into caller output pointer

        __atomic_store_n(&Slot->Sequence, Pos + static_cast<uint64_t>(Capacity), __ATOMIC_RELEASE);

        return true;
    }

    //---------------------------------
    // Receives the next typed item from the channel, returning false when closed and drained
    bool Receive(ItemType* OutValue)
    {
        uint32_t Spins = 0; // Spin counter throttling cooperative TaskSleepUs backoff on empty ring

        while (true)
        {
            if (this->TryReceive(OutValue))
            {
                return true;
            }

            if (this->View == nullptr)
            {
                return false;
            }

            if (__atomic_load_n(&this->View->Closed, __ATOMIC_ACQUIRE) != 0)
            {
                return this->TryReceive(OutValue);
            }

            SchedulerEngine::Safepoint();

            if (++Spins > 256U)
            {
                OsAPI::YieldHardwareThread();
            }
        }
    }
};

#endif
