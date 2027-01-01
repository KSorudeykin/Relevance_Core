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
// Architectural Layer: GNU/Linux x86_64 Fork/Exec Process Group Supervision
// Purpose: Parses child --group= flags and spawns isolated processes bound to PR_SET_PDEATHSIG(SIGKILL).

#ifdef __linux__

#include "OsAPI.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace OsAPI
{
//---------------------------------
// Inspects /proc/self/cmdline to determine whether this instance is parent (0) or group N
uint32_t ParseCommandLineGroupId()
{
    int Fd = open("/proc/self/cmdline", O_RDONLY); // POSIX file descriptor for /proc/self/cmdline

    if (Fd < 0)
    {
        return 0;
    }

    char    Buf[1024] = {};                             // Buffer reading null-delimited /proc/self/cmdline arguments
    ssize_t Bytes     = read(Fd, Buf, sizeof(Buf) - 1); // Byte count read from /proc/self/cmdline

    close(Fd);

    if (Bytes <= 0)
    {
        return 0;
    }

    const char Prefix[] = "--group="; // CLI flag prefix (--group=) searched in /proc/self/cmdline

    for (uint32_t Index = 0; Index < static_cast<uint32_t>(Bytes); Index++) // Zero-based scan index
    {
        bool Match = true; // True while candidate argument bytes match --group=

        for (uint32_t Offset = 0; Prefix[Offset] != '\0'; Offset++) // Character offset inside Prefix[]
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
    return reinterpret_cast<OsHandle>(static_cast<uintptr_t>(1));
}

//---------------------------------
// Self-launches an isolated child instance of the current executable with --group=<N>
OsHandle SpawnChildGroupProcess(OsHandle SupervisorHandle, uint32_t GroupId, const char* ChannelTag)
{
    (void)SupervisorHandle;

    char    ExePath[512] = {}; // Resolved executable path read from /proc/self/exe symlink
    ssize_t PathLen      = readlink("/proc/self/exe", ExePath, sizeof(ExePath) - 1); // Length of resolved executable path

    if (PathLen <= 0)
    {
        return nullptr;
    }

    ExePath[PathLen] = '\0';

    char     GroupArg[32] = "--group="; // Formatted --group=<N> argv[1] string passed to child execve
    uint32_t Pos          = 8;          // Write cursor into GroupArg
    char     Temp[12]     = {};         // Scratch decimal digit buffer used to format GroupId
    uint32_t Count        = 0;          // Digit count in Temp
    uint32_t Val          = GroupId;    // Working group ID copy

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

        for (uint32_t i = 0; TagPrefix[i] != '\0'; i++) // Character copy index
        {
            TagArg[TPos++] = TagPrefix[i];
        }

        for (uint32_t i = 0; ChannelTag[i] != '\0' && TPos + 1 < sizeof(TagArg); i++) // Character copy index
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

    pid_t ChildPid = static_cast<pid_t>(reinterpret_cast<intptr_t>(ProcessHandle)); // POSIX process ID of child group process

    int Status = 0; // Operation return status or completion code

    uint64_t Deadline = (TimeoutMs == InfiniteTimeoutMs) // Monotonic deadline in microseconds for non-blocking waitpid polling
                            ? ~0ULL
                            : (GetMonotonicMicroseconds() + (static_cast<uint64_t>(TimeoutMs) * 1000ULL));

    while (true)
    {
        pid_t Res = waitpid(ChildPid, &Status, WNOHANG); // Result status returned by waitpid()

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
                    *OutExitCode = 128U + static_cast<uint32_t>(WTERMSIG(Status)); // Signal exit code propagated to caller
                }
                else
                {
                    *OutExitCode = 1U; // Fallback non-zero exit status code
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
} // namespace OsAPI

#endif
