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
// Architectural Layer: GNU/Linux x86_64 POSIX Shared Memory & Binary File Export
// Purpose: Maps cross-process shm_open shared memory regions, creates directories, and writes raw binary files.

#ifdef __linux__

#include "OsAPI.hpp"

#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
//---------------------------------
// Sanitizes shared-memory channel names into leading-slash POSIX shm_open identifiers
void FormatShmName(const char* InputName, char* OutBuf, size_t OutCapacity)
{
    uint32_t Pos = 0; // Write cursor into OutBuf

    if (OutCapacity < 4)
    {
        return;
    }

    OutBuf[Pos++] = '/';

    for (uint32_t i = 0; InputName[i] != '\0' && Pos + 1 < OutCapacity; i++) // Character scan index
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
// Creates or opens a named cross-process shared-memory mapping and maps it read/write
bool OpenOrCreateSharedMemory(const char* Name, size_t SizeBytes, SharedMemoryRegion* OutRegion)
{
    if (Name == nullptr || OutRegion == nullptr || SizeBytes == 0)
    {
        return false;
    }

    char ShmName[128] = {}; // Formatted leading-slash POSIX shared-memory object name

    FormatShmName(Name, ShmName, sizeof(ShmName));

    int Fd = shm_open(ShmName, O_CREAT | O_RDWR, 0600); // POSIX shared-memory file descriptor

    if (Fd < 0)
    {
        return false;
    }

    if (ftruncate(Fd, static_cast<off_t>(SizeBytes)) != 0)
    {
        close(Fd);

        return false;
    }

    void* View = mmap(nullptr, SizeBytes, PROT_READ | PROT_WRITE, MAP_SHARED, Fd, 0); // Mapped virtual base address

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


//---------------------------------
// Creates DirPath and any missing intermediate parent directories via POSIX mkdir
bool CreateDirectoryRecursive(const char* DirPath)
{
    if (DirPath == nullptr || DirPath[0] == '\0')
    {
        return false;
    }

    char PathBuf[512] = {}; // Mutable path buffer stepped across '/' separators

    uint32_t Len = 0; // Total character length copied into PathBuf

    for (; DirPath[Len] != '\0' && Len + 1U < 512U; Len++)
    {
        char Ch = DirPath[Len]; // Current path character normalized to forward slash

        PathBuf[Len] = (Ch == '\\') ? '/' : Ch;
    }

    PathBuf[Len] = '\0';

    for (uint32_t i = 1; i < Len; i++) // Character index scanning directory separators
    {
        if (PathBuf[i] == '/')
        {
            PathBuf[i] = '\0';

            if (mkdir(PathBuf, 0755) != 0 && errno != EEXIST)
            {
                return false;
            }

            PathBuf[i] = '/';
        }
    }

    if (mkdir(PathBuf, 0755) != 0 && errno != EEXIST)
    {
        return false;
    }

    return true;
}


//---------------------------------
// Writes SizeBytes from Data to Path using direct POSIX open, write, and close syscalls
bool WriteBinaryFile(const char* Path, const void* Data, size_t SizeBytes)
{
    if (Path == nullptr || Data == nullptr)
    {
        return false;
    }

    int Fd = open(Path, O_WRONLY | O_CREAT | O_TRUNC, 0644); // POSIX file descriptor opened for binary tile export

    if (Fd < 0)
    {
        return false;
    }

    const uint8_t* BytePtr = static_cast<const uint8_t*>(Data); // Byte cursor advancing through Data buffer

    size_t Remaining = SizeBytes; // Remaining byte count to flush via write()

    while (Remaining > 0)
    {
        ssize_t Written = write(Fd, BytePtr, Remaining); // Byte count written by POSIX write() call

        if (Written <= 0)
        {
            close(Fd);

            return false;
        }

        BytePtr   += static_cast<size_t>(Written);
        Remaining -= static_cast<size_t>(Written);
    }

    close(Fd);

    return true;
}
} // namespace OsAPI

#endif
