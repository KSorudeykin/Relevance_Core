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
// Architectural Layer: Windows x64 Job-Object Process Isolation & Shared Memory Backend
// Purpose: Spawns child processes under JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE and maps cross-process shared memory via CreateFileMappingW.

#ifdef _WIN32

#include "OsAPI.hpp"
#include "Win32ABI.hpp"

namespace
{
// Win32 JOBOBJECT_BASIC_ACCOUNTING_INFORMATION I/O counter sub-structure
struct IoCountersBlock
{
    uint64_t ReadOperationCount;  // Total Win32 Job Object read I/O operations accounted
    uint64_t WriteOperationCount; // Total Win32 Job Object write I/O operations accounted
    uint64_t OtherOperationCount; // Total Win32 Job Object non-read/write I/O operations accounted
    uint64_t ReadTransferCount;   // Total Win32 Job Object bytes read across supervised processes
    uint64_t WriteTransferCount;  // Total Win32 Job Object bytes written across supervised processes
    uint64_t OtherTransferCount;  // Total Win32 Job Object non-read/write bytes transferred
};

// Win32 JOBOBJECT_BASIC_LIMIT_INFORMATION structure configuring kill-on-close
struct JobObjectBasicLimitInfo
{
    int64_t  PerProcessUserTimeLimit; // Per-process user-mode execution time limit (0 = unlimited)
    int64_t  PerJobUserTimeLimit;     // Job-wide user-mode execution time limit (0 = unlimited)
    uint32_t LimitFlags;              // Job limit flags bitmask (JobObjectLimitKillOnJobClose)
    uint32_t ReservedPad0;            // Explicit 32-bit alignment padding before size_t working set fields
    size_t   MinimumWorkingSetSize;   // Minimum working set size in bytes (0 = default)
    size_t   MaximumWorkingSetSize;   // Maximum working set size in bytes (0 = default)
    uint32_t ActiveProcessLimit;      // Maximum concurrent active processes allowed in the Job (0 = unlimited)
    uint32_t ReservedPad1;            // Explicit 32-bit alignment padding before Affinity mask
    size_t   Affinity;                // Processor affinity mask applied to processes in the Job
    uint32_t PriorityClass;           // Process priority class override for processes in the Job
    uint32_t SchedulingClass;         // Thread scheduling class override for processes in the Job
};

// Win32 JOBOBJECT_EXTENDED_LIMIT_INFORMATION structure (144 bytes on x64)
struct JobObjectExtendedLimitInfo
{
    JobObjectBasicLimitInfo BasicLimitInformation; // Embedded basic limit configuration block
    IoCountersBlock         IoInfo;                // Embedded I/O accounting counters block
    size_t                  ProcessMemoryLimit;    // Per-process virtual memory commit limit in bytes
    size_t                  JobMemoryLimit;        // Job-wide virtual memory commit limit in bytes
    size_t                  PeakProcessMemoryUsed; // Peak virtual memory committed by any single process in the Job
    size_t                  PeakJobMemoryUsed;     // Peak virtual memory committed across the entire Job
};

static_assert(sizeof(JobObjectExtendedLimitInfo) == 144, "JobObjectExtendedLimitInfo must be 144 bytes on x64");

alignas(64) JobObjectExtendedLimitInfo g_Win64ExtInfo; // Static 64-byte-aligned Job Object configuration passed to SetInformationJobObject

//---------------------------------
// Formats an unsigned 32-bit integer as UTF-16LE digits into a Win32 command-line buffer
void AppendUInt32Wide(uint16_t* Dest, uint32_t* InOutPos, uint32_t Value)
{
    uint16_t Temp[12];  // Scratch UTF-16LE digit buffer used to format decimal integers
    uint32_t Count = 0; // Number of elements or completed items

    if (Value == 0)
    {
        Temp[Count++] = L'0';
    }
    else
    {
        while (Value > 0)
        {
            Temp[Count++]  = static_cast<uint16_t>(L'0' + (Value % 10U));
            Value         /= 10U;
        }
    }

    while (Count > 0)
    {
        Dest[(*InOutPos)++] = Temp[--Count];
    }
}
} // namespace

namespace OsAPI
{
//---------------------------------
// 6. Hardware-Isolated Process Groups & Cross-Process Shared Memory
uint32_t ParseCommandLineGroupId()
{
    const uint16_t* CmdLine = Win32Abi::GetCommandLineW(); // UTF-16LE process command-line buffer from GetCommandLineW()

    if (CmdLine == nullptr)
    {
        return 0;
    }

    const uint16_t Prefix[] = {L'-', L'-', L'g', L'r', L'o',
                               L'u', L'p', L'=', 0}; // UTF-16LE flag prefix (--group=) searched in GetCommandLineW()

    for (uint32_t Index = 0; CmdLine[Index] != 0; Index++) // Zero-based loop iteration index
    {
        bool Match = true; // True while candidate command-line characters match --group=

        for (uint32_t Offset = 0; Prefix[Offset] != 0; Offset++) // Character offset inside Prefix during UTF-16LE comparison
        {
            if (CmdLine[Index + Offset] != Prefix[Offset])
            {
                Match = false;
                break;
            }
        }

        if (Match)
        {
            uint32_t Cursor = Index + 8U; // UTF-16LE index immediately after --group= where digits begin
            uint32_t Parsed = 0;          // Parsed unsigned child process group ID

            while (CmdLine[Cursor] >= L'0' && CmdLine[Cursor] <= L'9')
            {
                Parsed = (Parsed * 10U) + static_cast<uint32_t>(CmdLine[Cursor] - L'0');
                Cursor++;
            }

            return Parsed;
        }
    }

    return 0;
}

//---------------------------------
// Creates the OS-level parent supervisor handle enforcing child process lifetime cleanup
OsHandle CreateProcessGroupSupervisor()
{
    Win32Abi::Handle JobHandle = Win32Abi::CreateJobObjectW(nullptr, nullptr); // Win32 Job Object handle enforcing child process cleanup

    if (JobHandle == nullptr)
    {
        return nullptr;
    }

    uint8_t* RawBytes = reinterpret_cast<uint8_t*>(&g_Win64ExtInfo); // Byte size of Raw buffer or structure

    for (uint32_t i = 0; i < sizeof(g_Win64ExtInfo); i++) // Grid column or primary loop iteration index
    {
        RawBytes[i] = 0;
    }

    g_Win64ExtInfo.BasicLimitInformation.LimitFlags = Win32Abi::JobObjectLimitKillOnJobClose;

    if (Win32Abi::SetInformationJobObject(JobHandle, Win32Abi::JobObjectExtendedLimitInformation, &g_Win64ExtInfo,
                                          sizeof(g_Win64ExtInfo)) == 0)
    {
        Win32Abi::CloseHandle(JobHandle);

        return nullptr;
    }

    return JobHandle;
}

//---------------------------------
// Self-launches an isolated child instance of the current executable with --group=<N>
OsHandle SpawnChildGroupProcess(OsHandle SupervisorHandle, uint32_t GroupId, const char* ChannelTag)
{
    uint16_t ExePath[260] = {}; // UTF-16LE path to the current executable returned by GetModuleFileNameW
    uint32_t PathLen      = Win32Abi::GetModuleFileNameW(nullptr, ExePath, 260); // Character length of resolved executable path

    if (PathLen == 0 || PathLen >= 240)
    {
        return nullptr;
    }

    uint16_t CmdLine[360] = {}; // UTF-16LE child command line formatted as <ExePath> --group=<N>
    uint32_t Pos          = 0;  // Atomic ring buffer sequence position

    CmdLine[Pos++] = L'"';

    for (uint32_t Index = 0; Index < PathLen; Index++) // Zero-based loop iteration index
    {
        CmdLine[Pos++] = ExePath[Index];
    }

    CmdLine[Pos++] = L'"';

    const uint16_t GroupFlag[] = {L' ', L'-', L'-', L'g', L'r',
                                  L'o', L'u', L'p', L'=', 0}; // UTF-16LE literal ( --group=) appended to child command line

    for (uint32_t Index = 0; GroupFlag[Index] != 0; Index++) // Zero-based loop iteration index
    {
        CmdLine[Pos++] = GroupFlag[Index];
    }

    AppendUInt32Wide(CmdLine, &Pos, GroupId);

    if (ChannelTag != nullptr && ChannelTag[0] != '\0')
    {
        const uint16_t TagFlag[] = {L' ', L'-', L'-', L't',
                                    L'a', L'g', L'=', 0}; // UTF-16LE literal ( --tag=) appended when ChannelTag is specified

        for (uint32_t Index = 0; TagFlag[Index] != 0; Index++) // Zero-based loop iteration index
        {
            CmdLine[Pos++] = TagFlag[Index];
        }

        for (uint32_t Index = 0; ChannelTag[Index] != '\0' && Pos < 355; Index++) // Zero-based loop iteration index
        {
            CmdLine[Pos++] = static_cast<uint16_t>(static_cast<uint8_t>(ChannelTag[Index]));
        }
    }

    CmdLine[Pos] = 0;

    Win32Abi::StartupInfoW Si = {}; // Win32 STARTUPINFOW structure passed to CreateProcessW

    Win32Abi::ProcessInformation Pi = {}; // Win32 PROCESS_INFORMATION receiving spawned child process/thread handles

    Si.cb = sizeof(Si);

    if (Win32Abi::CreateProcessW(ExePath, CmdLine, nullptr, nullptr, 1, 0, nullptr, nullptr, &Si, &Pi) == 0)
    {
        return nullptr;
    }

    if (SupervisorHandle != nullptr)
    {
        Win32Abi::AssignProcessToJobObject(SupervisorHandle, Pi.hProcess);
    }

    Win32Abi::CloseHandle(Pi.hThread);

    return Pi.hProcess;
}

//---------------------------------
// Waits up to TimeoutMs for a child group process to exit and retrieves its exit status code
bool WaitChildProcess(OsHandle ProcessHandle, uint32_t TimeoutMs, uint32_t* OutExitCode)
{
    if (ProcessHandle == nullptr)
    {
        return false;
    }

    if (Win32Abi::WaitForSingleObject(ProcessHandle, TimeoutMs) != Win32Abi::WaitObject0)
    {
        return false;
    }

    if (OutExitCode != nullptr)
    {
        uint32_t ExitCode = 0; // Child process exit code retrieved via GetExitCodeProcess

        Win32Abi::GetExitCodeProcess(ProcessHandle, &ExitCode);

        *OutExitCode = ExitCode; // Exit status code propagated to caller
    }

    return true;
}

//---------------------------------
// Creates or opens a named cross-process shared-memory mapping and maps it read/write
bool OpenOrCreateSharedMemory(const char* Name, size_t SizeBytes, SharedMemoryRegion* OutRegion)
{
    if (Name == nullptr || OutRegion == nullptr || SizeBytes == 0)
    {
        return false;
    }

    uint16_t WideName[128] = {}; // UTF-16LE named section object path (Local\...) passed to CreateFileMappingW
    uint32_t Pos           = 0;  // Atomic ring buffer sequence position

    WideName[Pos++] = L'L';
    WideName[Pos++] = L'o';
    WideName[Pos++] = L'c';
    WideName[Pos++] = L'a';
    WideName[Pos++] = L'l';
    WideName[Pos++] = L'\\';

    for (uint32_t Index = 0; Name[Index] != '\0' && Pos < 126; Index++) // Zero-based loop iteration index
    {
        WideName[Pos++] = static_cast<uint16_t>(static_cast<uint8_t>(Name[Index]));
    }

    WideName[Pos] = 0;

    uint32_t SizeHigh = static_cast<uint32_t>(static_cast<uint64_t>(SizeBytes) >> 32); // Upper 32 bits of 64-bit shared-memory section size
    uint32_t SizeLow  = static_cast<uint32_t>(SizeBytes & 0xFFFFFFFFULL);              // Lower 32 bits of 64-bit shared-memory section size

    Win32Abi::Handle Mapping = Win32Abi::CreateFileMappingW( // Win32 section handle returned by CreateFileMappingW
        Win32Abi::InvalidHandleValue(), nullptr, Win32Abi::PageReadWrite, SizeHigh, SizeLow, WideName);

    if (Mapping == nullptr)
    {
        return false;
    }

    void* View = Win32Abi::MapViewOfFile(Mapping, Win32Abi::FileMapAllAccess, 0U, 0U,
                                         SizeBytes); // Mapped virtual base address of shared-memory region

    if (View == nullptr)
    {
        Win32Abi::CloseHandle(Mapping);

        return false;
    }

    OutRegion->Handle     = Mapping;
    OutRegion->MappedView = View;
    OutRegion->SizeBytes  = SizeBytes;
    OutRegion->LinuxShmFd = -1;

    return true;
}

//---------------------------------
// Unmaps the cross-process shared-memory view, closes its handle, and optionally unlinks it
void CloseSharedMemory(SharedMemoryRegion* Region, const char* UnlinkNameOrNull)
{
    (void)UnlinkNameOrNull;

    if (Region == nullptr)
    {
        return;
    }

    if (Region->MappedView != nullptr)
    {
        Win32Abi::UnmapViewOfFile(Region->MappedView);
        Region->MappedView = nullptr;
    }

    if (Region->Handle != nullptr)
    {
        Win32Abi::CloseHandle(Region->Handle);
        Region->Handle = nullptr;
    }
}
} // namespace OsAPI

#endif
