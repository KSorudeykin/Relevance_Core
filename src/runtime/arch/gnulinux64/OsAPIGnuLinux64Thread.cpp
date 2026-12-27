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
// Architectural Layer: GNU/Linux x86_64 NUMA Topology & Pthread Pinning Backend
// Purpose: Parses /sys/devices/system/node cpulists, installs per-thread alternate signal stacks, and pins worker pthreads to physical cores.

#ifdef __linux__

#include "OsAPI.hpp"

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

namespace
{
constexpr size_t kSigAltStackBytes = 65536ULL; // Per-worker alternate signal stack size (64 KB) for SIGSEGV traps

// Bootstrap argument block and 64 KB alternate signal stack for pinned Linux pthreads
struct LinuxWorkerThreadContext
{
    OsAPI::ThreadEntryFn Entry;                      // Worker thread entry function invoked after NUMA core pinning
    void*                Argument;                   // Opaque argument pointer forwarded to Entry
    uint8_t              NumaNodeId;                 // Physical NUMA node ID to which this OS worker thread is pinned
    uint32_t             LocalWorkerIndex;           // Zero-based worker ordinal selecting target logical core on NumaNodeId
    alignas(16) uint8_t AltStack[kSigAltStackBytes]; // 64 KB alternate signal stack installed via sigaltstack on this pthread
};

//---------------------------------
// Parses /sys/devices/system/node/node<N>/cpulist into a cpu_set_t bitmask
bool LoadNodeCpuMask(uint8_t NodeId, cpu_set_t* OutMask)
{
    CPU_ZERO(OutMask);

    char     Path[64] = "/sys/devices/system/node/node"; // Sysfs path buffer (/sys/devices/system/node/node<N>/cpulist)
    uint32_t Pos      = 29;                              // Atomic ring buffer sequence position

    if (NodeId >= 10)
    {
        Path[Pos++] = static_cast<char>('0' + (NodeId / 10));
    }

    Path[Pos++] = static_cast<char>('0' + (NodeId % 10));

    const char Suffix[] = "/cpulist"; // Sysfs filename suffix (/cpulist) appended after node ID

    for (uint32_t i = 0; Suffix[i] != '\0'; i++) // Grid column or primary loop iteration index
    {
        Path[Pos++] = Suffix[i];
    }

    Path[Pos] = '\0';

    int Fd = open(Path, O_RDONLY); // POSIX file or socket descriptor

    if (Fd < 0)
    {
        return false;
    }

    char    Buf[256] = {};                             // Buffer holding ASCII CPU list read from sysfs cpulist
    ssize_t Bytes    = read(Fd, Buf, sizeof(Buf) - 1); // Byte size of  buffer or structure

    close(Fd);

    if (Bytes <= 0)
    {
        return false;
    }

    uint32_t Cursor = 0; // Character scan index parsing comma/range tokens in cpulist

    while (Cursor < static_cast<uint32_t>(Bytes))
    {
        while (Cursor < static_cast<uint32_t>(Bytes) &&
               (Buf[Cursor] == ' ' || Buf[Cursor] == ',' || Buf[Cursor] == '\n' || Buf[Cursor] == '\r'))
        {
            Cursor++;
        }

        if (Cursor >= static_cast<uint32_t>(Bytes))
        {
            break;
        }

        uint32_t StartCpu = 0; // First logical CPU ID in a parsed cpulist range

        while (Cursor < static_cast<uint32_t>(Bytes) && Buf[Cursor] >= '0' && Buf[Cursor] <= '9')
        {
            StartCpu = (StartCpu * 10U) + static_cast<uint32_t>(Buf[Cursor] - '0');
            Cursor++;
        }

        uint32_t EndCpu = StartCpu; // Last logical CPU ID (inclusive) in a parsed cpulist range

        if (Cursor < static_cast<uint32_t>(Bytes) && Buf[Cursor] == '-')
        {
            Cursor++;
            EndCpu = 0;

            while (Cursor < static_cast<uint32_t>(Bytes) && Buf[Cursor] >= '0' && Buf[Cursor] <= '9')
            {
                EndCpu = (EndCpu * 10U) + static_cast<uint32_t>(Buf[Cursor] - '0');
                Cursor++;
            }
        }

        for (uint32_t Cpu = StartCpu; Cpu <= EndCpu && Cpu < CPU_SETSIZE; Cpu++) // Logical CPU index added to OutMask via CPU_SET
        {
            CPU_SET(Cpu, OutMask);
        }
    }

    return (CPU_COUNT(OutMask) > 0);
}

//---------------------------------
// POSIX thread trampoline installing sigaltstack & pinning thread to its NUMA core
void* LinuxWorkerStartRoutine(void* RawCtx)
{
    LinuxWorkerThreadContext* Ctx = static_cast<LinuxWorkerThreadContext*>(RawCtx); // Open libibverbs HCA device context pointer

    stack_t AltStack = {}; // sigaltstack descriptor installing Ctx->AltStack on the worker pthread

    AltStack.ss_sp    = Ctx->AltStack;
    AltStack.ss_size  = sizeof(Ctx->AltStack);
    AltStack.ss_flags = 0;
    sigaltstack(&AltStack, nullptr);

    cpu_set_t NodeCpus; // CPU affinity bitmask of all logical cores belonging to NumaNodeId

    if (LoadNodeCpuMask(Ctx->NumaNodeId, &NodeCpus))
    {
        int TotalCpus = CPU_COUNT(&NodeCpus); // Number of online logical cores on target NUMA node

        if (TotalCpus > 0)
        {
            uint32_t TargetOrdinal =
                Ctx->LocalWorkerIndex % static_cast<uint32_t>(TotalCpus); // Modulo core index selecting target core within NUMA node

            uint32_t Seen = 0; // Count of online node CPUs scanned while locating LocalWorkerIndex

            for (uint32_t Cpu = 0; Cpu < CPU_SETSIZE; Cpu++) // Logical CPU ID tested for membership in NodeCpus
            {
                if (CPU_ISSET(Cpu, &NodeCpus))
                {
                    if (Seen == TargetOrdinal)
                    {
                        cpu_set_t SingleCore; // Single-core cpu_set_t pinning this pthread to one physical core

                        CPU_ZERO(&SingleCore);

                        CPU_SET(Cpu, &SingleCore);

                        pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &SingleCore);
                        break;
                    }

                    Seen++;
                }
            }
        }
    }

    OsAPI::ThreadEntryFn Entry = Ctx->Entry; // Local copy of Ctx->Entry saved before freeing bootstrap context

    void* Arg = Ctx->Argument; // Typed task or thread argument pointer

    uint32_t Ret = Entry(Arg); // Exit status code returned by worker thread entry routine

    munmap(Ctx, sizeof(LinuxWorkerThreadContext));

    return reinterpret_cast<void*>(static_cast<uintptr_t>(Ret));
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

    uint32_t Count = 0; // Number of elements or completed items

    cpu_set_t Mask; // Temporary cpu_set_t probing whether sysfs node has online CPUs

    for (uint8_t Node = 0; Node < MaxNumaNodes && Count < MaxNodes;
         Node++) // Candidate NUMA node ID (0..MaxNumaNodes-1) probed for online cores
    {
        if (LoadNodeCpuMask(Node, &Mask))
        {
            OutNodeIds[Count++] = Node;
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

    LinuxWorkerThreadContext* Ctx = static_cast<LinuxWorkerThreadContext*>( // Heap-allocated bootstrap context passed to pthread_create
        mmap(nullptr, sizeof(LinuxWorkerThreadContext), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));

    if (Ctx == MAP_FAILED)
    {
        return nullptr;
    }

    Ctx->Entry            = Entry;
    Ctx->Argument         = Argument;
    Ctx->NumaNodeId       = NumaNodeId;
    Ctx->LocalWorkerIndex = LocalWorkerIndex;

    pthread_t ThreadId = 0; // POSIX pthread_t handle returned by pthread_create

    if (pthread_create(&ThreadId, nullptr, &LinuxWorkerStartRoutine, Ctx) != 0)
    {
        munmap(Ctx, sizeof(LinuxWorkerThreadContext));

        return nullptr;
    }

    return reinterpret_cast<OsHandle>(static_cast<uintptr_t>(ThreadId));
}

//---------------------------------
// Blocks until the target OS worker thread exits and releases its thread handle
void JoinAndCloseThread(OsHandle ThreadHandle)
{
    if (ThreadHandle != nullptr)
    {
        pthread_t ThreadId =
            static_cast<pthread_t>(reinterpret_cast<uintptr_t>(ThreadHandle)); // OS thread identifier handle returned on worker creation

        pthread_join(ThreadId, nullptr);
    }
}

//---------------------------------
// Yields the current hardware thread time slice to peer runnable threads on the core
void YieldHardwareThread()
{
    sched_yield();
}

//---------------------------------
// Sleeps the calling OS thread for Milliseconds (used only outside scheduled tasks)
void SleepMilliseconds(uint32_t Milliseconds)
{
    struct timespec Req = {}; // POSIX timespec sleep duration for nanosleep

    Req.tv_sec  = static_cast<time_t>(Milliseconds / 1000U);
    Req.tv_nsec = static_cast<long>((Milliseconds % 1000U) * 1000000UL);
    nanosleep(&Req, nullptr);
}

//---------------------------------
// 7. Unbuffered Standard Output Console
void WriteStdOut(const char* Text, uint32_t Length)
{
    if (Text != nullptr && Length > 0)
    {
        ssize_t Ignored = write(STDOUT_FILENO, Text, Length); // Byte count returned by POSIX write() to STDOUT_FILENO

        (void)Ignored;
    }
}
} // namespace OsAPI

#endif
