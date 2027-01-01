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
// Architectural Layer: Cross-Platform OS Abstraction Interface (Windows x64 & GNU/Linux x86_64)
// Purpose: Isolates all kernel/OS primitives (NUMA memory, huge pages, guard traps, thread pinning, futex parking, high-res timers, process groups, shared memory, and zero-syscall network rings) behind a single Zero-CRT C++20 namespace.

#ifndef OS_API_HPP
#define OS_API_HPP

#include <stddef.h>
#include <stdint.h>

//---------------------------------
// Unified Zero-CRT / Low-Level OS Abstraction Layer (Windows x64 & GNU/Linux x86_64)
namespace OsAPI
{
constexpr uint32_t MaxPriorities     = 16;          // Maximum supported scheduling priority buckets (16)
constexpr uint32_t MaxWorkersPerNode = 64;          // Maximum pinned OS worker threads per NUMA node (64)
constexpr uint32_t MaxNumaNodes      = 64;          // Maximum physical NUMA nodes supported per cluster (64)
constexpr uint32_t InfiniteTimeoutMs = 0xFFFFFFFFU; // Timeout or elapsed duration in milliseconds

// Hardware MMU page protection modes mapped to Win32 PAGE_* or Linux PROT_* flags
enum class PageProtect : uint32_t
{
    NoAccess  = 0, // Hardware page unreadable and unwritable (traps all access)
    ReadWrite = 1, // Normal readable and writable user-space memory page
    Guard     = 2  // Win32 PAGE_GUARD | PAGE_READWRITE; Linux PROT_NONE tripwire page
};

typedef void* OsHandle;
typedef uint32_t (*ThreadEntryFn)(void* Argument);
typedef void (*FatalGuardHandlerFn)(uint64_t FaultAddress);

//---------------------------------
// Cross-platform x86_64 context switch (switch_win64.S / switch_gnulinux64.S)
extern "C" void switch_context(void* FromContext, void* ToContext);

//---------------------------------
// 1. Virtual Memory, NUMA Allocation, Huge Pages, & Hardware Guard Pages
void* AllocNumaPages(size_t SizeBytes, uint8_t PreferredNumaNode);

void* AllocHugePages(size_t SizeBytes, uint8_t PreferredNumaNode);

void FreeHugePages(void* Address, size_t SizeBytes);

bool ProtectPages(void* Address, size_t SizeBytes, PageProtect Protection);

void FreePages(void* Address, size_t SizeBytes);

//---------------------------------
// 2. Hardware Stack/Heap Overflow Trap (VEH on Win64; SIGSEGV + sigaltstack on Linux)
bool InstallFatalGuardHandler(FatalGuardHandlerFn Handler);

[[noreturn]] void TerminateProcessImmediate(uint32_t ExitCode);

//---------------------------------
// 3. NUMA Topology & Thread Pinning
uint32_t GetPopulatedNumaNodes(uint8_t* OutNodeIds, uint32_t MaxNodes);

OsHandle SpawnPinnedWorkerThread(ThreadEntryFn Entry, void* Argument, uint8_t NumaNodeId, uint32_t LocalWorkerIndex);

void JoinAndCloseThread(OsHandle ThreadHandle);

void YieldHardwareThread();

void SleepMilliseconds(uint32_t Milliseconds);

//---------------------------------
// 4. Sub-Microsecond Worker Parking (WaitOnAddress on Win64; SYS_futex on Linux)
void FutexWait32(volatile uint32_t* Address, uint32_t ExpectedValue, uint32_t TimeoutMs);

void FutexWakeOne32(volatile uint32_t* Address);

void FutexWakeAll32(volatile uint32_t* Address);

//---------------------------------
// 5. Monotonic Clock & High-Resolution Watchdog Timer
uint64_t GetMonotonicMicroseconds();

OsHandle CreateHighResTimer();

bool WaitHighResTimer(OsHandle TimerHandle, uint32_t IntervalUs);

void CloseOsHandle(OsHandle Handle);

//---------------------------------
// 6. Hardware-Isolated Process Groups & Cross-Process Shared Memory
uint32_t ParseCommandLineGroupId();

OsHandle CreateProcessGroupSupervisor();

OsHandle SpawnChildGroupProcess(OsHandle SupervisorHandle, uint32_t GroupId, const char* ChannelTag);

bool WaitChildProcess(OsHandle ProcessHandle, uint32_t TimeoutMs, uint32_t* OutExitCode);

// Cross-platform handle, mapped view pointer, and byte size for shared memory
struct SharedMemoryRegion
{
    OsHandle Handle;     // Native OS file mapping handle (Win32 HANDLE or nullptr on Linux)
    void*    MappedView; // Virtual base address of the mapped shared-memory region
    size_t   SizeBytes;  // Size in bytes of the shared-memory mapping
    int32_t  LinuxShmFd; // POSIX shm_open file descriptor (-1 on Windows)
};

bool OpenOrCreateSharedMemory(const char* Name, size_t SizeBytes, SharedMemoryRegion* OutRegion);

void CloseSharedMemory(SharedMemoryRegion* Region, const char* UnlinkNameOrNull);

//---------------------------------
// 7. Unbuffered Standard Output Console & Binary File Export
void WriteStdOut(const char* Text, uint32_t Length);

bool CreateDirectoryRecursive(const char* DirPath);

bool WriteBinaryFile(const char* Path, const void* Data, size_t SizeBytes);

//---------------------------------
// 8. Non-Blocking Cluster Network Transport (Zero-MPI HPC)
typedef uintptr_t NetSocket;

constexpr NetSocket InvalidNetSocket = static_cast<NetSocket>(-1); // Sentinel invalid network socket descriptor/handle (-1)

bool NetInitialize();

NetSocket NetListenTcp(uint16_t Port);

NetSocket NetAcceptConnected(NetSocket ListenSock, uint32_t TimeoutMs);

NetSocket NetConnectTcp(const char* IpAddress, uint16_t Port, uint32_t TimeoutMs);

int32_t NetSendNonBlocking(NetSocket Sock, const void* Data, uint32_t Bytes);

int32_t NetRecvNonBlocking(NetSocket Sock, void* Buffer, uint32_t Bytes);

void NetCloseSocket(NetSocket Sock);

// Registered zero-syscall send/receive ring buffers and socket endpoint state
struct NetRingEndpoint
{
    NetSocket Socket;            // Underlying connected non-blocking TCP socket handle
    void*     BackendState;      // Opaque pointer to RioEndpointState or IoUringEndpointState
    uint8_t*  SendBuffer;        // Page-aligned pre-registered DMA send buffer pointer
    uint8_t*  RecvBuffer;        // Page-aligned pre-registered DMA receive buffer pointer
    uint32_t  BufferCapacity;    // Byte capacity of SendBuffer and RecvBuffer
    bool      ZeroSyscallActive; // True when zero-syscall RDMA, io_uring, or RIO ring I/O is active
};

bool NetRingCreate(NetSocket ConnectedSock, uint32_t MaxPacketBytes, NetRingEndpoint* OutEndpoint);

void NetRingDestroy(NetRingEndpoint* Endpoint);

bool NetRingPostSend(NetRingEndpoint* Endpoint, const void* Data, uint32_t Bytes);

bool NetRingPostRecv(NetRingEndpoint* Endpoint, uint32_t ExpectedBytes);

int32_t NetRingPollSend(NetRingEndpoint* Endpoint);

int32_t NetRingPollRecv(NetRingEndpoint* Endpoint, void* OutBuffer, uint32_t ExpectedBytes);
} // namespace OsAPI

#endif
