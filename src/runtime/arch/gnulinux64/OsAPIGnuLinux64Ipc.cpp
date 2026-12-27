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
// Architectural Layer: GNU/Linux x86_64 Fork/Exec Process Groups & POSIX Shared Memory
// Purpose: Spawns child group processes with PR_SET_PDEATHSIG(SIGKILL) lifetime guarantees and maps cross-process shm_open shared memory.

#ifdef __linux__

#include "OsAPI.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
//---------------------------------
// Sanitizes shared-memory channel names into leading-slash POSIX shm_open identifiers
void FormatShmName(const char* InputName, char* OutBuf, size_t OutCapacity)
{
    uint32_t Pos = 0; // Atomic ring buffer sequence position

    if (OutCapacity < 4)
    {
        return;
    }

    OutBuf[Pos++] = '/';

    for (uint32_t i = 0; InputName[i] != '\0' && Pos + 1 < OutCapacity; i++) // Grid column or primary loop iteration index
    {
        char Ch = InputName[i]; // Current character inspected while sanitizing POSIX shm_open name

        if (Ch == '\\' || Ch == '/')
        {
            Ch = '_';
        }

        OutBuf[Pos++] = Ch;
    }

    OutBuf[Pos] = '\0';
}
} // namespace

namespace OsAPI
{
//---------------------------------
// 6. Hardware-Isolated Process Groups & Cross-Process Shared Memory
uint32_t ParseCommandLineGroupId()
{
    int Fd = open("/proc/self/cmdline", O_RDONLY); // POSIX file or socket descriptor

    if (Fd < 0)
    {
        return 0;
    }

    char    Buf[1024] = {};                             // Buffer reading null-delimited /proc/self/cmdline arguments
    ssize_t Bytes     = read(Fd, Buf, sizeof(Buf) - 1); // Byte size of  buffer or structure

    close(Fd);

    if (Bytes <= 0)
    {
        return 0;
    }

    const char Prefix[] = "--group="; // CLI flag prefix (--group=) searched in /proc/self/cmdline

    for (uint32_t Index = 0; Index < static_cast<uint32_t>(Bytes); Index++) // Zero-based loop iteration index
    {
        bool Match = true; // True while candidate argument bytes match --group=

        for (uint32_t Offset = 0; Prefix[Offset] != '\0'; Offset++) // Character offset inside Prefix[] during command-line comparison
        {
            if (Buf[Index + Offset] != Prefix[Offset])
            {
                Match = false;
                break;
            }
        }

        if (Match)
        {
            uint32_t Cursor = Index + 8U; // Character index immediately after --group= where digits begin
            uint32_t Parsed = 0;          // Parsed unsigned child group ID value

            while (Buf[Cursor] >= '0' && Buf[Cursor] <= '9')
            {
                Parsed = (Parsed * 10U) + static_cast<uint32_t>(Buf[Cursor] - '0');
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
    // Linux child processes register PR_SET_PDEATHSIG(SIGKILL) on fork()
    return reinterpret_cast<OsHandle>(static_cast<uintptr_t>(1));
}

//---------------------------------
// Self-launches an isolated child instance of the current executable with --group=<N>
OsHandle SpawnChildGroupProcess(OsHandle SupervisorHandle, uint32_t GroupId, const char* ChannelTag)
{
    (void)SupervisorHandle;

    char    ExePath[512] = {}; // Resolved executable path read from /proc/self/exe symlink
    ssize_t PathLen      = readlink("/proc/self/exe", ExePath, sizeof(ExePath) - 1); // Character length of resolved executable path

    if (PathLen <= 0)
    {
        return nullptr;
    }

    ExePath[PathLen] = '\0';

    char     GroupArg[32] = "--group="; // Formatted --group=<N> argv[1] string passed to child execve
    uint32_t Pos          = 8;          // Atomic ring buffer sequence position
    char     Temp[12]     = {};         // Scratch decimal digit buffer used to format GroupId
    uint32_t Count        = 0;          // Number of elements or completed items
    uint32_t Val          = GroupId;    // Dequeued scalar value

    if (Val == 0)
    {
        Temp[Count++] = '0';
    }
    else
    {
        while (Val > 0)
        {
            Temp[Count++]  = static_cast<char>('0' + (Val % 10U));
            Val           /= 10U;
        }
    }
    while (Count > 0)
    {
        GroupArg[Pos++] = Temp[--Count];
    }

    GroupArg[Pos] = '\0';

    char TagArg[128] = {}; // Formatted --tag=<Name> argv[2] string isolating child namespaces

    if (ChannelTag != nullptr && ChannelTag[0] != '\0')
    {
        const char TagPrefix[] = "--tag="; // CLI flag prefix (--tag=) appended when ChannelTag is provided
        uint32_t   TPos        = 0;        // Write cursor into TagArg[]

        for (uint32_t i = 0; TagPrefix[i] != '\0'; i++) // Grid column or primary loop iteration index
        {
            TagArg[TPos++] = TagPrefix[i];
        }
        for (uint32_t i = 0; ChannelTag[i] != '\0' && TPos + 1 < sizeof(TagArg); i++) // Grid column or primary loop iteration index
        {
            TagArg[TPos++] = ChannelTag[i];
        }

        TagArg[TPos] = '\0';
    }

    pid_t ChildPid = fork(); // POSIX process ID of spawned child group process

    if (ChildPid < 0)
    {
        return nullptr;
    }

    if (ChildPid == 0)
    {
        // Automatically kill child group if parent supervisor exits or crashes
        prctl(PR_SET_PDEATHSIG, SIGKILL);

        char* Argv[4] = {// Null-terminated argument vector passed to execve in forked child
                         ExePath, GroupArg, (TagArg[0] != '\0') ? TagArg : nullptr, nullptr};

        execv(ExePath, Argv);

        syscall(SYS_exit_group, 127);

        __builtin_unreachable();
    }

    return reinterpret_cast<OsHandle>(static_cast<intptr_t>(ChildPid));
}

//---------------------------------
// Waits up to TimeoutMs for a child group process to exit and retrieves its exit status code
bool WaitChildProcess(OsHandle ProcessHandle, uint32_t TimeoutMs, uint32_t* OutExitCode)
{
    if (ProcessHandle == nullptr)
    {
        return false;
    }

    pid_t ChildPid = static_cast<pid_t>(reinterpret_cast<intptr_t>(ProcessHandle)); // POSIX process ID of spawned child group process

    int Status = 0; // Operation return status or completion code

    uint64_t Deadline = (TimeoutMs == InfiniteTimeoutMs) // Monotonic deadline in microseconds for non-blocking waitpid polling
                            ? ~0ULL
                            : (GetMonotonicMicroseconds() + (static_cast<uint64_t>(TimeoutMs) * 1000ULL));

    while (true)
    {
        pid_t Res = waitpid(ChildPid, &Status, WNOHANG); // Result status returned by waitpid() or RIO completion

        if (Res == ChildPid)
        {
            if (OutExitCode != nullptr)
            {
                if (WIFEXITED(Status))
                {
                    *OutExitCode = static_cast<uint32_t>(WEXITSTATUS(Status)); // Exit status code propagated to caller
                }

                else if (WIFSIGNALED(Status))
                {
                    *OutExitCode = 128U + static_cast<uint32_t>(WTERMSIG(Status)); // Exit status code propagated to caller
                }
                else
                {
                    *OutExitCode = 1U; // Exit status code propagated to caller
                }
            }

            return true;
        }

        if (Res < 0 || GetMonotonicMicroseconds() >= Deadline)
        {
            return false;
        }

        SleepMilliseconds(1);
    }
}

//---------------------------------
// Creates or opens a named cross-process shared-memory mapping and maps it read/write
bool OpenOrCreateSharedMemory(const char* Name, size_t SizeBytes, SharedMemoryRegion* OutRegion)
{
    if (Name == nullptr || OutRegion == nullptr || SizeBytes == 0)
    {
        return false;
    }

    char ShmName[128] = {}; // Formatted leading-slash POSIX shared-memory object name

    FormatShmName(Name, ShmName, sizeof(ShmName));

    int Fd = shm_open(ShmName, O_CREAT | O_RDWR, 0600); // POSIX file or socket descriptor

    if (Fd < 0)
    {
        return false;
    }

    if (ftruncate(Fd, static_cast<off_t>(SizeBytes)) != 0)
    {
        close(Fd);

        return false;
    }

    void* View = mmap(nullptr, SizeBytes, PROT_READ | PROT_WRITE, MAP_SHARED, Fd, 0); // Mapped virtual base address of shared-memory region

    if (View == MAP_FAILED)
    {
        close(Fd);

        return false;
    }

    OutRegion->Handle     = nullptr;
    OutRegion->MappedView = View;
    OutRegion->SizeBytes  = SizeBytes;
    OutRegion->LinuxShmFd = Fd;

    return true;
}

//---------------------------------
// Unmaps the cross-process shared-memory view, closes its handle, and optionally unlinks it
void CloseSharedMemory(SharedMemoryRegion* Region, const char* UnlinkNameOrNull)
{
    if (Region == nullptr)
    {
        return;
    }

    if (Region->MappedView != nullptr && Region->SizeBytes > 0)
    {
        munmap(Region->MappedView, Region->SizeBytes);
        Region->MappedView = nullptr;
    }

    if (Region->LinuxShmFd >= 0)
    {
        close(Region->LinuxShmFd);
        Region->LinuxShmFd = -1;
    }

    if (UnlinkNameOrNull != nullptr)
    {
        char ShmName[128] = {}; // Formatted POSIX shared-memory object name passed to shm_unlink

        FormatShmName(UnlinkNameOrNull, ShmName, sizeof(ShmName));

        shm_unlink(ShmName);
    }
}
} // namespace OsAPI

#endif
