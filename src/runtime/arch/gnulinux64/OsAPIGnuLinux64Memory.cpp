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
// Architectural Layer: GNU/Linux x86_64 Virtual Memory, Huge Pages, & SIGSEGV Trap Backend
// Purpose: Implements mmap + SYS_mbind NUMA allocation, MAP_HUGETLB 2 MB huge pages, mprotect guard pages, and sigaltstack SIGSEGV overflow trapping.

#ifdef __linux__

#include "OsAPI.hpp"

#include <signal.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef MAP_HUGETLB
#define MAP_HUGETLB 0x40000
#endif

#ifndef MADV_HUGEPAGE
#define MADV_HUGEPAGE 14
#endif

namespace
{
constexpr int32_t  kMpolPreferred    = 1;         // Linux MPOL_PREFERRED (1) NUMA memory policy constant
constexpr uint32_t kMpolMfMove       = (1U << 1); // Linux MPOL_MF_MOVE flag migrating existing pages to target NUMA node
constexpr size_t   kSigAltStackBytes = 65536ULL;  // Alternate signal stack size (64 KB) for handling stack-overflow SIGSEGV

OsAPI::FatalGuardHandlerFn g_FatalGuardCallback =
    nullptr; // Registered runtime callback invoked when an alternate-stack SIGSEGV fault occurs

alignas(16) uint8_t g_MainAltStack[kSigAltStackBytes]; // Static 64 KB alternate signal stack registered on the main thread

//---------------------------------
// Alternate-stack SIGSEGV handler trapping task stack and guarded heap overflow violations
void LinuxSegvSignalHandler(int SigNum, siginfo_t* Info, void* UContext)
{
    (void)SigNum;
    (void)UContext;

    uint64_t FaultAddr =
        (Info != nullptr) ? reinterpret_cast<uint64_t>(Info->si_addr) : 0ULL; // Faulting memory address extracted from siginfo_t::si_addr

    if (g_FatalGuardCallback != nullptr)
    {
        g_FatalGuardCallback(FaultAddr);
    }

    syscall(SYS_exit_group, 0x57AC0F10);

    __builtin_unreachable();
}
} // namespace

namespace OsAPI
{
//---------------------------------
// 1. Virtual Memory, NUMA Allocation, Huge Pages, & Hardware Guard Pages
void* AllocNumaPages(size_t SizeBytes, uint8_t PreferredNumaNode)
{
    void* Ptr = mmap(nullptr, SizeBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1,
                     0); // Virtual memory pointer returned by OS page or heap allocator

    if (Ptr == MAP_FAILED)
    {
        return nullptr;
    }

    if (PreferredNumaNode < 64)
    {
        unsigned long NodeMask = (1UL << PreferredNumaNode); // 64-bit logical processor bitmask for target NUMA node

        syscall(SYS_mbind, Ptr, SizeBytes, kMpolPreferred, &NodeMask, 64UL, kMpolMfMove);
    }

    return Ptr;
}

//---------------------------------
// Allocates 2 MB huge/large pages on PreferredNumaNode with automatic standard-page fallback
void* AllocHugePages(size_t SizeBytes, uint8_t PreferredNumaNode)
{
    constexpr size_t kHugePageAlign = 2ULL * 1024ULL * 1024ULL; // 2 MB huge-page alignment granularity (2,097,152 bytes)
    size_t AlignedBytes = (SizeBytes + (kHugePageAlign - 1ULL)) & ~(kHugePageAlign - 1ULL); // Byte size of Aligned buffer or structure

    void* Ptr = mmap(nullptr, AlignedBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB, -1,
                     0); // Virtual memory pointer returned by OS page or heap allocator

    if (Ptr != MAP_FAILED)
    {
        if (PreferredNumaNode < 64)
        {
            unsigned long NodeMask = (1UL << PreferredNumaNode); // 64-bit logical processor bitmask for target NUMA node

            syscall(SYS_mbind, Ptr, AlignedBytes, kMpolPreferred, &NodeMask, 64UL, kMpolMfMove);
        }

        return Ptr;
    }

    Ptr = AllocNumaPages(SizeBytes, PreferredNumaNode);

    if (Ptr != nullptr)
    {
        madvise(Ptr, SizeBytes, MADV_HUGEPAGE);
    }

    return Ptr;
}

//---------------------------------
// Releases 2 MB huge/large page virtual memory allocations back to the OS
void FreeHugePages(void* Address, size_t SizeBytes)
{
    FreePages(Address, SizeBytes);
}

//---------------------------------
// Applies hardware MMU page permissions (NoAccess, ReadWrite, or Guard) to a page range
bool ProtectPages(void* Address, size_t SizeBytes, PageProtect Protection)
{
    int Prot = PROT_NONE; // POSIX mprotect bitmask (PROT_NONE or PROT_READ | PROT_WRITE)

    if (Protection == PageProtect::ReadWrite)
    {
        Prot = PROT_READ | PROT_WRITE;
    }

    return (mprotect(Address, SizeBytes, Prot) == 0);
}

//---------------------------------
// Releases virtual memory pages allocated via AllocNumaPages back to the OS
void FreePages(void* Address, size_t SizeBytes)
{
    if (Address != nullptr && SizeBytes > 0)
    {
        munmap(Address, SizeBytes);
    }
}

//---------------------------------
// 2. Hardware Stack/Heap Overflow Trap (SIGSEGV + sigaltstack)
bool InstallFatalGuardHandler(FatalGuardHandlerFn Handler)
{
    g_FatalGuardCallback = Handler;

    stack_t AltStack = {}; // sigaltstack descriptor registering g_MainAltStack with the kernel

    AltStack.ss_sp    = g_MainAltStack;
    AltStack.ss_size  = sizeof(g_MainAltStack);
    AltStack.ss_flags = 0;
    sigaltstack(&AltStack, nullptr);

    struct sigaction Sa = {}; // POSIX sigaction handler configuration for alternate-stack SIGSEGV

    Sa.sa_sigaction = &LinuxSegvSignalHandler;
    sigemptyset(&Sa.sa_mask);
    Sa.sa_flags = SA_SIGINFO | SA_ONSTACK;

    return (sigaction(SIGSEGV, &Sa, nullptr) == 0);
}

//---------------------------------
// Terminates the process immediately via direct kernel syscall without CRT/DLL teardown
[[noreturn]] void TerminateProcessImmediate(uint32_t ExitCode)
{
    syscall(SYS_exit_group, static_cast<long>(ExitCode));

    __builtin_unreachable();
}
} // namespace OsAPI

#endif
