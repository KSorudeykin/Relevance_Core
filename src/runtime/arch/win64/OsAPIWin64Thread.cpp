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
// Architectural Layer: Windows x64 NUMA Topology & Thread Pinning Backend
// Purpose: Discovers active NUMA nodes via GetNumaNodeProcessorMaskEx, pins worker threads to physical cores via SetThreadGroupAffinity, and writes unbuffered stdout.

#ifdef _WIN32

#include "OsAPI.hpp"
#include "Win32ABI.hpp"

namespace
{
// Bootstrap argument block passing entry routine and NUMA core target to CreateThread
struct Win64WorkerThreadContext
{
    OsAPI::ThreadEntryFn Entry;            // Worker thread entry function invoked after Win32 core pinning
    void*                Argument;         // Opaque argument pointer forwarded to Entry
    uint8_t              NumaNodeId;       // Physical NUMA node ID to which this OS worker thread is pinned
    uint32_t             LocalWorkerIndex; // Zero-based worker ordinal selecting target logical core on NumaNodeId
};

//---------------------------------
// Pins calling OS thread to a logical core within NumaNodeId
void PinWin64ThreadToNumaCore(uint8_t TargetNodeId, uint32_t LocalWorkerIndex)
{
    Win32Abi::GroupAffinity NodeMask = {}; // GROUP_AFFINITY bitmask of logical processors in NumaNodeId

    if (Win32Abi::GetNumaNodeProcessorMaskEx(static_cast<uint16_t>(TargetNodeId), &NodeMask) == 0 || NodeMask.Mask == 0)
    {
        return;
    }

    uint32_t AvailableCores = 0;             // Population count of online logical cores in NodeMask.Mask
    uint64_t CountMask      = NodeMask.Mask; // Working bitmask shifted/cleared to count set bits in NodeMask.Mask

    while (CountMask != 0)
    {
        CountMask &= (CountMask - 1ULL);
        AvailableCores++;
    }

    uint32_t TargetBitOrdinal = LocalWorkerIndex % AvailableCores; // Ordinal index (LocalWorkerIndex mod AvailableCores) of target core bit
    uint64_t ScanMask         = NodeMask.Mask;                     // Working copy of NodeMask.Mask scanned to isolate TargetBitOrdinal
    uint64_t SelectedCoreMask = 0;                                 // Single-bit processor affinity mask isolating the target logical core

    for (uint32_t Found = 0; Found <= TargetBitOrdinal; Found++) // Loop ordinal stepping through set bits of ScanMask
    {
        uint64_t LowestBit = ScanMask & (~ScanMask + 1ULL); // Lowest isolated set processor bit in NodeMask

        SelectedCoreMask = LowestBit;

        ScanMask ^= LowestBit; // Clears lowest set bit of ScanMask via bit-twiddling (ScanMask ^= LowestBit)
    }

    if (SelectedCoreMask != 0)
    {
        Win32Abi::GroupAffinity PinAffinity = {}; // Single-core GROUP_AFFINITY structure passed to SetThreadGroupAffinity

        PinAffinity.Group = NodeMask.Group;
        PinAffinity.Mask  = SelectedCoreMask;

        Win32Abi::SetThreadGroupAffinity(Win32Abi::GetCurrentThread(), &PinAffinity, nullptr);
    }
}

//---------------------------------
// Win32 __stdcall thread entry trampoline forwarding to OsAPI::ThreadEntryFn
uint32_t __stdcall Win64WorkerStartRoutine(void* RawCtx)
{
    Win64WorkerThreadContext* Ctx = static_cast<Win64WorkerThreadContext*>(RawCtx); // Open libibverbs HCA device context pointer

    PinWin64ThreadToNumaCore(Ctx->NumaNodeId, Ctx->LocalWorkerIndex);

    OsAPI::ThreadEntryFn Entry = Ctx->Entry; // Local copy of Ctx->Entry saved before freeing bootstrap context

    void* Arg = Ctx->Argument; // Typed task or thread argument pointer

    Win32Abi::VirtualFree(Ctx, 0, Win32Abi::MemRelease);

    return Entry(Arg);
}
} // namespace

namespace OsAPI
{
//---------------------------------
// 3. NUMA Topology & Thread Pinning
uint32_t GetPopulatedNumaNodes(uint8_t* OutNodeIds, uint32_t MaxNodes)
{
    if (OutNodeIds == nullptr || MaxNodes == 0)
    {
        return 0;
    }

    uint32_t HighestNode = 0; // Highest NUMA node index reported by GetNumaHighestNodeNumber

    if (Win32Abi::GetNumaHighestNodeNumber(&HighestNode) == 0)
    {
        HighestNode = 0;
    }

    if (HighestNode >= MaxNumaNodes)
    {
        HighestNode = MaxNumaNodes - 1U;
    }

    uint32_t Count = 0; // Number of elements or completed items

    for (uint32_t RawNode = 0; RawNode <= HighestNode && Count < MaxNodes; RawNode++) // Candidate NUMA node index (0..HighestNode) probed for online cores
    {
        Win32Abi::GroupAffinity NodeMask = {}; // GROUP_AFFINITY queried to verify whether RawNode has active processors

        if (Win32Abi::GetNumaNodeProcessorMaskEx(static_cast<uint16_t>(RawNode), &NodeMask) != 0 && NodeMask.Mask != 0)
        {
            OutNodeIds[Count++] = static_cast<uint8_t>(RawNode);
        }
    }

    if (Count == 0)
    {
        OutNodeIds[0] = 0;
        Count         = 1;
    }

    return Count;
}

//---------------------------------
// Spawns an OS worker thread pinned to a logical core on NumaNodeId
OsHandle SpawnPinnedWorkerThread(ThreadEntryFn Entry, void* Argument, uint8_t NumaNodeId, uint32_t LocalWorkerIndex)
{
    if (Entry == nullptr)
    {
        return nullptr;
    }

    Win64WorkerThreadContext* Ctx = static_cast<Win64WorkerThreadContext*>( // Heap-allocated bootstrap context passed to Win32 CreateThread
        Win32Abi::VirtualAlloc(nullptr, sizeof(Win64WorkerThreadContext), Win32Abi::MemReserve | Win32Abi::MemCommit,
                               Win32Abi::PageReadWrite));

    if (Ctx == nullptr)
    {
        return nullptr;
    }

    Ctx->Entry            = Entry;
    Ctx->Argument         = Argument;
    Ctx->NumaNodeId       = NumaNodeId;
    Ctx->LocalWorkerIndex = LocalWorkerIndex;

    uint32_t ThreadId = 0; // Numeric Win32 thread ID returned by CreateThread

    Win32Abi::Handle ThreadHandle = Win32Abi::CreateThread( // Win32 thread handle returned by CreateThread
        nullptr, 0, &Win64WorkerStartRoutine, Ctx, 0, &ThreadId);

    if (ThreadHandle == nullptr)
    {
        Win32Abi::VirtualFree(Ctx, 0, Win32Abi::MemRelease);

        return nullptr;
    }

    return ThreadHandle;
}

//---------------------------------
// Blocks until the target OS worker thread exits and releases its thread handle
void JoinAndCloseThread(OsHandle ThreadHandle)
{
    if (ThreadHandle != nullptr)
    {
        Win32Abi::WaitForSingleObject(ThreadHandle, Win32Abi::InfiniteTimeout);
        Win32Abi::CloseHandle(ThreadHandle);
    }
}

//---------------------------------
// Yields the current hardware thread time slice to peer runnable threads on the core
void YieldHardwareThread()
{
    Win32Abi::SwitchToThread();
}

//---------------------------------
// Sleeps the calling OS thread for Milliseconds (used only outside scheduled tasks)
void SleepMilliseconds(uint32_t Milliseconds)
{
    Win32Abi::Sleep(Milliseconds);
}

//---------------------------------
// 7. Unbuffered Standard Output Console
void WriteStdOut(const char* Text, uint32_t Length)
{
    if (Text == nullptr || Length == 0)
    {
        return;
    }

    Win32Abi::Handle StdOut = Win32Abi::GetStdHandle(Win32Abi::StdOutputHandle); // Win32 standard output console handle

    if (StdOut != nullptr)
    {
        uint32_t Written = 0; // Output count of bytes written by Win32 WriteFile

        Win32Abi::WriteFile(StdOut, Text, Length, &Written, nullptr);
    }
}
} // namespace OsAPI

#endif
