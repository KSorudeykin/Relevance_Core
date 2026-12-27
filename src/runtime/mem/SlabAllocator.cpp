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
// Architectural Layer: Hardware-Guarded NUMA Heap Allocator
// Purpose: Overrides malloc, free, realloc, and global C++ operator new/delete with right-aligned 16 KB guard pages, per-task ownership checks, double-free traps, and NoAccess quarantine.

#include "SchedulerEngine.hpp"
#include <new>

namespace
{
constexpr size_t kPageBytes            = 4096ULL;                          // Hardware MMU page size in bytes (4096)
constexpr size_t kHeaderPageBytes      = 4096ULL;                          // 4 KB readable metadata page
constexpr size_t kGuardPageBytes       = 12288ULL;                         // 12 KB Guard
constexpr size_t kNoAccessBytes        = 4096ULL;                          // 4 KB NoAccess
constexpr size_t kTotalTailGuardBytes  = kGuardPageBytes + kNoAccessBytes; // Combined 16 KB tail guard region (4 KB Guard + 12 KB NoAccess)
constexpr uint32_t kHeapMagicAllocated = 0x51AB51ABU; // Magic signature (0x51AB51AB) marking an active guarded heap block
constexpr uint32_t kHeapMagicFreed     = 0xF3EEF3EEU; // Poison signature (0xF3EEF3EE) trapping double-free and UAF

// 64-byte metadata header stored on the 4 KB page preceding each guarded heap block
struct alignas(16) GuardedHeapHeader
{
    uint64_t          AllocationBase;    // Base virtual address of the entire guarded page allocation
    uint64_t          PayloadPageBase;   // Start virtual address of the readable/writable payload pages
    uint64_t          PayloadPagesBytes; // Total byte size of the rounded-up payload page region
    uint64_t          GuardStart;        // Start virtual address of the trailing 16 KB PAGE_GUARD zone
    uint64_t          RequestedSize;     // Original byte size requested by caller of malloc()
    TaskContext*      OwnerTask;         // Pointer to user-space task control block and guarded stack
    volatile uint32_t Magic;             // Atomic state magic word detecting double-free and corrupt headers
    uint32_t          ReservedPad;       // Explicit structure padding preserving 64-byte cache-line alignment
};

static_assert(sizeof(GuardedHeapHeader) == 64, "GuardedHeapHeader must remain 64-byte aligned");

//---------------------------------
// Resolves the currently executing TaskContext* and its preferred NUMA node
inline TaskContext* GetCurrentTaskAndNode(uint8_t* OutNumaNode)
{
    WorkerControl* Worker = SchedulerEngine::GetCurrentWorkerFromTls(); // Active OS worker thread control block resolved from TLS

    if (Worker != nullptr && Worker->CurrentTask != nullptr)
    {
        if (OutNumaNode != nullptr)
        {
            *OutNumaNode = Worker->CurrentTask->PreferredNumaNode; // Preferred physical NUMA node ID assigned to calling task
        }

        return Worker->CurrentTask;
    }

    if (OutNumaNode != nullptr)
    {
        *OutNumaNode = 0; // Preferred physical NUMA node ID assigned to calling task
    }

    return nullptr;
}
} // namespace

extern "C"
{
    void* memcpy(void* Dest, const void* Src, size_t Count);

    //---------------------------------
    // Allocates NUMA-local pages: [4 KB Header] [Payload Pages] [12 KB Guard] [4 KB NoAccess]
    void* malloc(size_t Size)
    {
        size_t AlignedPayload = (Size + 15ULL) & ~15ULL; // Requested size rounded up to 16-byte ABI alignment

        if (AlignedPayload == 0)
        {
            AlignedPayload = 16ULL;
        }

        size_t PayloadPagesBytes =
            (AlignedPayload + (kPageBytes - 1ULL)) & ~(kPageBytes - 1ULL); // Byte size of PayloadPages buffer or structure

        size_t TotalBytes = kHeaderPageBytes + PayloadPagesBytes + kTotalTailGuardBytes; // Total allocation size: 4 KB header + payload pages + 16 KB guard

        uint8_t TargetNode = 0; // Target NUMA node ID assigned to the task

        TaskContext* OwnerTask = GetCurrentTaskAndNode(&TargetNode); // TaskContext owning the guarded heap allocation

        uint8_t* RawBase =
            static_cast<uint8_t*>(OsAPI::AllocNumaPages(TotalBytes, TargetNode)); // Base virtual address of guarded page allocation

        if (RawBase == nullptr)
        {
            return nullptr;
        }

        uint8_t* PayloadPageStart = RawBase + kHeaderPageBytes;           // Virtual address immediately following the 4 KB header page
        uint8_t* GuardZoneStart   = PayloadPageStart + PayloadPagesBytes; // Virtual address of the 4 KB one-shot PAGE_GUARD tripwire
        uint8_t* NoAccessStart    = GuardZoneStart + kGuardPageBytes;     // Virtual address of the 12 KB PAGE_NOACCESS hard trap zone

        OsAPI::ProtectPages(GuardZoneStart, kGuardPageBytes, OsAPI::PageProtect::Guard);
        OsAPI::ProtectPages(NoAccessStart, kNoAccessBytes, OsAPI::PageProtect::NoAccess);

        // Right-align user buffer directly against GuardZoneStart so any overflow hits Guard immediately
        uint8_t* UserPtr = GuardZoneStart - AlignedPayload; // Right-aligned user payload pointer adjacent to guard page

        GuardedHeapHeader* Header =
            reinterpret_cast<GuardedHeapHeader*>(RawBase); // 64-byte GuardedHeapHeader metadata block on preceding 4 KB page

        Header->AllocationBase    = reinterpret_cast<uint64_t>(RawBase);
        Header->PayloadPageBase   = reinterpret_cast<uint64_t>(PayloadPageStart);
        Header->PayloadPagesBytes = PayloadPagesBytes;
        Header->GuardStart        = reinterpret_cast<uint64_t>(GuardZoneStart);
        Header->RequestedSize     = Size;
        Header->OwnerTask         = OwnerTask;
        Header->ReservedPad       = 0;

        __atomic_store_n(&Header->Magic, kHeapMagicAllocated, __ATOMIC_RELEASE);

        return UserPtr;
    }

    //---------------------------------
    // Validates ownership & Magic header, traps double-free (0xBADC0DE), & quarantines payload
    void free(void* Ptr)
    {
        if (Ptr == nullptr)
        {
            return;
        }

        uintptr_t Addr = reinterpret_cast<uintptr_t>(Ptr); // Integer virtual address of user heap pointer

        if ((Addr & 15ULL) != 0 || Addr < (kHeaderPageBytes + 16ULL))
        {
            OsAPI::TerminateProcessImmediate(0xBADC0DE);
        }

        uintptr_t PayloadFirstPage = (Addr - 1ULL) & ~(kPageBytes - 1ULL); // 4 KB page-aligned start address of user payload region

        GuardedHeapHeader* Header = reinterpret_cast<GuardedHeapHeader*>(
            PayloadFirstPage - kHeaderPageBytes); // 64-byte GuardedHeapHeader metadata block on preceding 4 KB page

        uint32_t ExpectedMagic = kHeapMagicAllocated; // Expected kHeapMagicAllocated value for atomic CAS double-free check

        if (!__atomic_compare_exchange_n(&Header->Magic, &ExpectedMagic, kHeapMagicFreed, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            OsAPI::TerminateProcessImmediate(0xBADC0DE);
        }

        TaskContext* CallerTask = GetCurrentTaskAndNode(nullptr); // TaskContext invoking free() checked against block OwnerTask

        if (Header->OwnerTask != nullptr && CallerTask != nullptr && Header->OwnerTask != CallerTask)
        {
            OsAPI::TerminateProcessImmediate(0xBADC0DE);
        }

        void* PayloadBase =
            reinterpret_cast<void*>(Header->PayloadPageBase); // Base virtual address of user payload pages quarantined on free()

        size_t PayloadBytes = static_cast<size_t>(Header->PayloadPagesBytes); // Byte size of Payload buffer or structure

        OsAPI::ProtectPages(PayloadBase, PayloadBytes, OsAPI::PageProtect::NoAccess);
    }

    //---------------------------------
    // Reallocates into a fresh hardware-guarded block and quarantines the old block
    void* realloc(void* Ptr, size_t NewSize)
    {
        if (Ptr == nullptr)
        {
            return malloc(NewSize);
        }

        if (NewSize == 0)
        {
            free(Ptr);

            return nullptr;
        }

        uintptr_t Addr             = reinterpret_cast<uintptr_t>(Ptr);     // Integer virtual address of user heap pointer
        uintptr_t PayloadFirstPage = (Addr - 1ULL) & ~(kPageBytes - 1ULL); // 4 KB page-aligned start address of user payload region

        GuardedHeapHeader* OldHeader = reinterpret_cast<GuardedHeapHeader*>(
            PayloadFirstPage - kHeaderPageBytes); // Metadata header preceding existing block in realloc()

        if (__atomic_load_n(&OldHeader->Magic, __ATOMIC_ACQUIRE) != kHeapMagicAllocated)
        {
            OsAPI::TerminateProcessImmediate(0xBADC0DE);
        }

        size_t OldSize = static_cast<size_t>(OldHeader->RequestedSize); // Byte size of Old buffer or structure

        void* NewPtr = malloc(NewSize); // Newly allocated guarded heap block returned by realloc()

        if (NewPtr == nullptr)
        {
            return nullptr;
        }

        size_t CopyBytes = (OldSize < NewSize) ? OldSize : NewSize; // Minimum of OldSize and NewSize preserved during realloc copy

        memcpy(NewPtr, Ptr, CopyBytes);

        free(Ptr);

        return NewPtr;
    }
}


//---------------------------------
// Global C++ operator new / operator delete overloads routed through guarded heap
void* operator new(size_t Size)
{
    void* Ptr = malloc(Size); // Virtual memory pointer returned by OS page or heap allocator

    if (Ptr == nullptr)
    {
        OsAPI::TerminateProcessImmediate(0xDEAD);
    }

    return Ptr;
}

void* operator new[](size_t Size)
{
    return ::operator new(Size);
}


//---------------------------------
// Executes new routine
void* operator new(size_t Size, const std::nothrow_t&) noexcept
{
    return malloc(Size);
}

void* operator new[](size_t Size, const std::nothrow_t&) noexcept
{
    return malloc(Size);
}


//---------------------------------
// Executes delete routine
void operator delete(void* Ptr) noexcept
{
    free(Ptr);
}

void operator delete[](void* Ptr) noexcept
{
    free(Ptr);
}


//---------------------------------
// Executes delete routine
void operator delete(void* Ptr, size_t) noexcept
{
    free(Ptr);
}

void operator delete[](void* Ptr, size_t) noexcept
{
    free(Ptr);
}


//---------------------------------
// Executes delete routine
void operator delete(void* Ptr, const std::nothrow_t&) noexcept
{
    free(Ptr);
}

void operator delete[](void* Ptr, const std::nothrow_t&) noexcept
{
    free(Ptr);
}
