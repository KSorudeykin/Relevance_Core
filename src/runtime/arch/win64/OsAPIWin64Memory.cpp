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
// Architectural Layer: Windows x64 Virtual Memory, Huge Pages, & VEH Guard Backend
// Purpose: Implements NUMA-local VirtualAllocExNuma, 2 MB MEM_LARGE_PAGES arenas, VirtualProtect guard zones, and the Vectored Exception Handler trapping stack/heap overflows.

#ifdef _WIN32

#include "OsAPI.hpp"
#include "Win32ABI.hpp"

namespace
{
OsAPI::FatalGuardHandlerFn g_Win64FatalGuardCallback =
    nullptr; // Registered runtime callback invoked when a Windows PAGE_GUARD fault occurs

volatile uint32_t g_Win64VehRegistered = 0; // Atomic once-flag guarding Vectored Exception Handler registration on Windows

//---------------------------------
// Vectored Exception Handler trapping task stack & guarded heap PAGE_GUARD faults
int32_t __stdcall Win64GuardVectoredHandler(Win32Abi::ExceptionPointers* Info)
{
    if (Info != nullptr && Info->Record != nullptr)
    {
        uint32_t Code         = Info->Record->ExceptionCode; // Win32 SEH exception code inspected for PAGE_GUARD or stack overflow
        uint64_t FaultAddress = 0ULL;                        // Faulting virtual memory address extracted from ExceptionInformation

        if (Info->Record->NumberParameters >= 2)
        {
            FaultAddress = Info->Record->ExceptionInformation[1];
        }

        if (Code == Win32Abi::ExceptionStackOverflow)
        {
            Win32Abi::NtTerminateProcess(Win32Abi::GetCurrentProcess(), 0x57AC0F10U);
        }

        if (Code == Win32Abi::ExceptionGuardPageViolation)
        {
            if (g_Win64FatalGuardCallback != nullptr)
            {
                g_Win64FatalGuardCallback(FaultAddress);
            }

            uintptr_t PageAligned = static_cast<uintptr_t>(FaultAddress) & ~4095ULL; // 4 KB page-aligned address containing FaultAddress

            for (uintptr_t BackPages = 1; BackPages <= 64; BackPages++) // Backward page offset (1..64) scanning for GuardedHeapHeader magic
            {
                uintptr_t CandidateHeaderAddr =
                    PageAligned - (BackPages * 4096ULL); // Candidate 4 KB-aligned GuardedHeapHeader base address

                if (CandidateHeaderAddr < 0x10000ULL)
                {
                    break;
                }

                const uint32_t* MagicPtr = reinterpret_cast<const uint32_t*>(
                    CandidateHeaderAddr + 48ULL); // Pointer to 32-bit Magic signature inside candidate header page

                uint32_t MagicVal = *MagicPtr; // 32-bit magic signature read from candidate header page

                if (MagicVal == 0x51AB51ABU || MagicVal == 0xF3EEF3EEU)
                {
                    Win32Abi::NtTerminateProcess(Win32Abi::GetCurrentProcess(), 0x57AC0F10U);
                }
            }
        }

        if (Code == 0xC0000005U && g_Win64FatalGuardCallback != nullptr)
        {
            g_Win64FatalGuardCallback(FaultAddress);
        }
    }

    return Win32Abi::ExceptionContinueSearch;
}
} // namespace

namespace OsAPI
{
//---------------------------------
// Allocates page-aligned virtual memory bound to PreferredNumaNode
void* AllocNumaPages(size_t SizeBytes, uint8_t PreferredNumaNode)
{
    void* Ptr = Win32Abi::VirtualAllocExNuma( // NUMA-local virtual memory base pointer returned by VirtualAllocExNuma
        Win32Abi::GetCurrentProcess(), nullptr, SizeBytes, Win32Abi::MemReserve | Win32Abi::MemCommit, Win32Abi::PageReadWrite,
        static_cast<uint32_t>(PreferredNumaNode));

    if (Ptr == nullptr)
    {
        Ptr = Win32Abi::VirtualAlloc(nullptr, SizeBytes, Win32Abi::MemReserve | Win32Abi::MemCommit, Win32Abi::PageReadWrite);
    }

    return Ptr;
}

//---------------------------------
// Allocates 2 MB huge/large pages on PreferredNumaNode with automatic standard-page fallback
void* AllocHugePages(size_t SizeBytes, uint8_t PreferredNumaNode)
{
    constexpr size_t kLargePageAlign = 2ULL * 1024ULL * 1024ULL; // 2 MB large-page alignment granularity (2,097,152 bytes)
    size_t AlignedBytes = (SizeBytes + (kLargePageAlign - 1ULL)) & ~(kLargePageAlign - 1ULL); // Byte size of Aligned buffer or structure

    void* Ptr = Win32Abi::VirtualAllocExNuma( // Large-page virtual memory base pointer returned by VirtualAllocExNuma
        Win32Abi::GetCurrentProcess(), nullptr, AlignedBytes, Win32Abi::MemReserve | Win32Abi::MemCommit | Win32Abi::MemLargePages,
        Win32Abi::PageReadWrite, static_cast<uint32_t>(PreferredNumaNode));

    if (Ptr == nullptr)
    {
        Ptr = AllocNumaPages(SizeBytes, PreferredNumaNode);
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
    uint32_t WinProtect = Win32Abi::PageNoAccess; // Translated Win32 PAGE_* protection constant passed to VirtualProtect

    if (Protection == PageProtect::ReadWrite)
    {
        WinProtect = Win32Abi::PageReadWrite;
    }

    else if (Protection == PageProtect::Guard)
    {
        WinProtect = Win32Abi::PageReadWrite | Win32Abi::PageGuard;
    }

    uint32_t OldProtect = 0; // Output variable receiving previous page protection from VirtualProtect

    return (Win32Abi::VirtualProtect(Address, SizeBytes, WinProtect, &OldProtect) != 0);
}

//---------------------------------
// Releases virtual memory pages allocated via AllocNumaPages back to the OS
void FreePages(void* Address, size_t SizeBytes)
{
    (void)SizeBytes;

    if (Address != nullptr)
    {
        Win32Abi::VirtualFree(Address, 0, Win32Abi::MemRelease);
    }
}

//---------------------------------
// Installs the process-wide VEH or alternate-stack SIGSEGV trap for guard-page faults
bool InstallFatalGuardHandler(FatalGuardHandlerFn Handler)
{
    g_Win64FatalGuardCallback = Handler;

    uint32_t Expected = 0; // Expected atomic value for compare-exchange

    if (__atomic_compare_exchange_n(&g_Win64VehRegistered, &Expected, 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        return (Win32Abi::AddVectoredExceptionHandler(1U, &Win64GuardVectoredHandler) != nullptr);
    }

    return true;
}

//---------------------------------
// Terminates the process immediately via direct kernel syscall without CRT/DLL teardown
[[noreturn]] void TerminateProcessImmediate(uint32_t ExitCode)
{
    Win32Abi::NtTerminateProcess(Win32Abi::GetCurrentProcess(), ExitCode);
    Win32Abi::ExitProcess(ExitCode);

    __builtin_unreachable();
}
} // namespace OsAPI

#endif
