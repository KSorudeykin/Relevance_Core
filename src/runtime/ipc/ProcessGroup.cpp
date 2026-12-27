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
// Architectural Layer: Hardware-Isolated Process Group Manager Implementation
// Purpose: Launches child group processes, tracks exit status codes, and enforces supervisor lifetime cleanup.

#include "ProcessGroup.hpp"

//---------------------------------
// Inspects the process command line to determine whether this instance is parent (0) or group N
uint32_t ProcessGroupManager::ParseCurrentGroupId()
{
    return OsAPI::ParseCommandLineGroupId();
}


//---------------------------------
// Initializes subsystem state, queues, ring slots, or OS handles prior to execution
bool ProcessGroupManager::Initialize()
{
    this->ActiveCount = 0;

    for (uint32_t Index = 0; Index < MaxManagedGroups; Index++) // Zero-based loop iteration index
    {
        this->ProcessHandles[Index] = nullptr;
        this->GroupIds[Index]       = 0;
    }

    this->SupervisorHandle = OsAPI::CreateProcessGroupSupervisor();

    return (this->SupervisorHandle != nullptr);
}


//---------------------------------
// Launches an isolated child process assigned to group N under supervisor lifetime control
bool ProcessGroupManager::SpawnGroup(uint32_t GroupId, const char* ChannelTag)
{
    if (this->SupervisorHandle == nullptr || this->ActiveCount >= MaxManagedGroups)
    {
        return false;
    }

    OsAPI::OsHandle ChildHandle = OsAPI::SpawnChildGroupProcess(this->SupervisorHandle, GroupId,
                                                                ChannelTag); // OS process handle for newly spawned isolated child group

    if (ChildHandle == nullptr)
    {
        return false;
    }

    uint32_t Slot = this->ActiveCount++; // Target Vyukov ring buffer slot pointer

    this->ProcessHandles[Slot] = ChildHandle;
    this->GroupIds[Slot]       = GroupId;

    return true;
}


//---------------------------------
// Waits for all spawned child process groups to exit and reports failure count and first error
uint32_t ProcessGroupManager::WaitAllGroups(uint32_t* OutFirstNonZeroExitCode)
{
    uint32_t FailedCount = 0; // Number of supervised child processes that exited with non-zero code

    if (OutFirstNonZeroExitCode != nullptr)
    {
        *OutFirstNonZeroExitCode = 0; // First non-zero child exit code written to caller output pointer
    }

    for (uint32_t Index = 0; Index < this->ActiveCount; Index++) // Zero-based loop iteration index
    {
        if (this->ProcessHandles[Index] != nullptr)
        {
            uint32_t ExitCode = 0; // Exit code retrieved from WaitChildProcess for the current child

            if (!OsAPI::WaitChildProcess(this->ProcessHandles[Index], 15000U, &ExitCode))
            {
                FailedCount++;

                if (OutFirstNonZeroExitCode != nullptr && *OutFirstNonZeroExitCode == 0)
                {
                    *OutFirstNonZeroExitCode =
                        0xDEAD0000U | this->GroupIds[Index]; // First non-zero child exit code written to caller output pointer
                }

                continue;
            }

            if (ExitCode != 0)
            {
                FailedCount++;

                if (OutFirstNonZeroExitCode != nullptr && *OutFirstNonZeroExitCode == 0)
                {
                    *OutFirstNonZeroExitCode = ExitCode; // First non-zero child exit code written to caller output pointer
                }
            }
        }
    }

    return FailedCount;
}


//---------------------------------
// Tears down zero-syscall network rings, closes peer sockets, and releases OS handles
void ProcessGroupManager::Destroy()
{
    for (uint32_t Index = 0; Index < this->ActiveCount; Index++) // Zero-based loop iteration index
    {
        if (this->ProcessHandles[Index] != nullptr)
        {
            OsAPI::CloseOsHandle(this->ProcessHandles[Index]);
            this->ProcessHandles[Index] = nullptr;
        }
    }

    this->ActiveCount = 0;

    if (this->SupervisorHandle != nullptr)
    {
        OsAPI::CloseOsHandle(this->SupervisorHandle);
        this->SupervisorHandle = nullptr;
    }
}
