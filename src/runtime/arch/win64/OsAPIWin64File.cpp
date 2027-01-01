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
// Architectural Layer: Windows x64 Zero-CRT Directory & Binary File Writer
// Purpose: Creates output directories recursively and writes raw binary tile snapshots via Win32 IAT calls.

#ifdef _WIN32

#include "OsAPI.hpp"
#include "Win32ABI.hpp"

namespace OsAPI
{
//---------------------------------
// Creates DirPath and any missing intermediate parent directories via CreateDirectoryW
bool CreateDirectoryRecursive(const char* DirPath)
{
    if (DirPath == nullptr || DirPath[0] == '\0')
    {
        return false;
    }

    uint16_t WideBuf[512] = {}; // Mutable UTF-16LE path buffer stepped across path separators

    uint32_t Len = 0; // Total character length copied into WideBuf

    for (; DirPath[Len] != '\0' && Len + 1U < 512U; Len++)
    {
        char Ch = DirPath[Len]; // Current path character normalized to backslash

        WideBuf[Len] = (Ch == '/') ? L'\\' : static_cast<uint16_t>(static_cast<uint8_t>(Ch));
    }

    WideBuf[Len] = 0;

    for (uint32_t i = 1; i < Len; i++) // Character index scanning directory separators
    {
        if (WideBuf[i] == L'\\')
        {
            if (i == 2U && WideBuf[1] == L':')
            {
                continue;
            }

            WideBuf[i] = 0;
            Win32Abi::CreateDirectoryW(WideBuf, nullptr);
            WideBuf[i] = L'\\';
        }
    }

    Win32Abi::CreateDirectoryW(WideBuf, nullptr);

    return true;
}


//---------------------------------
// Writes SizeBytes from Data to Path using direct Win32 CreateFileW and WriteFile calls
bool WriteBinaryFile(const char* Path, const void* Data, size_t SizeBytes)
{
    if (Path == nullptr || Data == nullptr)
    {
        return false;
    }

    uint16_t WidePath[512] = {}; // UTF-16LE file path converted from ASCII/UTF-8 Path

    uint32_t Pos = 0; // Write cursor into WidePath

    for (; Path[Pos] != '\0' && Pos + 1U < 512U; Pos++)
    {
        WidePath[Pos] = static_cast<uint16_t>(static_cast<uint8_t>(Path[Pos]));
    }

    WidePath[Pos] = 0;

    Win32Abi::Handle FileHandle = Win32Abi::CreateFileW( // Native Win32 file handle opened for binary write
        WidePath, Win32Abi::GenericWrite, 0U, nullptr, Win32Abi::CreateAlways, Win32Abi::FileAttributeNormal, nullptr);

    if (FileHandle == nullptr || FileHandle == Win32Abi::InvalidHandleValue())
    {
        return false;
    }

    const uint8_t* BytePtr = static_cast<const uint8_t*>(Data); // Byte cursor advancing through Data buffer

    size_t Remaining = SizeBytes; // Remaining byte count to flush via WriteFile

    while (Remaining > 0)
    {
        uint32_t Chunk = (Remaining > 0x40000000ULL) ? 0x40000000U
                                                   : static_cast<uint32_t>(Remaining); // Bounded 32-bit chunk size per WriteFile call

        uint32_t Written = 0; // Actual byte count written by WriteFile

        if (Win32Abi::WriteFile(FileHandle, BytePtr, Chunk, &Written, nullptr) == 0 || Written == 0)
        {
            Win32Abi::CloseHandle(FileHandle);

            return false;
        }

        BytePtr   += Written;
        Remaining -= static_cast<size_t>(Written);
    }

    Win32Abi::CloseHandle(FileHandle);

    return true;
}
} // namespace OsAPI

#endif
