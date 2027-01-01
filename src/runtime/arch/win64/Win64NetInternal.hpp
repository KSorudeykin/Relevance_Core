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
// Architectural Layer: Windows x64 Network Internal Helpers
// Purpose: Provides RIO endpoint state tracking, IPv4 string parsing, TCP_NODELAY/non-blocking socket configuration, and freestanding memory copy helpers.

#ifndef WIN64_NET_INTERNAL_HPP
#define WIN64_NET_INTERNAL_HPP

#include "OsAPI.hpp"
#include "Win32NetABI.hpp"

#ifdef _WIN32

namespace Win64NetInternal
{
// Per-socket Winsock2 Registered I/O buffer IDs, request queue, and completion queues
struct RioEndpointState
{
    Win32Abi::RioBufferId SendBufId;            // Registered RIO buffer ID for pre-pinned send buffer
    Win32Abi::RioBufferId RecvBufId;            // Registered RIO buffer ID for pre-pinned receive buffer
    Win32Abi::RioCq       SendCq;               // RIO Completion Queue handle for outbound send completions
    Win32Abi::RioCq       RecvCq;               // RIO Completion Queue handle for inbound receive completions
    Win32Abi::RioRq       ReqQueue;             // RIO Request Queue binding Socket to SendCq and RecvCq
    uint32_t              SendBytesTransferred; // Cumulative bytes transmitted across partial RIO send completions
    uint32_t              SendBytesTarget;      // Total payload bytes requested for the active RIO send
    uint32_t              RecvBytesTransferred; // Cumulative bytes received across partial RIO receive completions
    uint32_t              RecvBytesTarget;      // Total payload bytes expected for the active RIO receive
};

extern Win32Abi::RioExtensionFunctionTable g_RioTable; // Resolved Winsock2 Registered I/O (RIO) function pointer table

bool EnsureRioLoaded(uintptr_t Sock);

//---------------------------------
// Converts a 16-bit TCP port number from host byte order to network big-endian order
inline uint16_t HostToNet16(uint16_t Val)
{
    return static_cast<uint16_t>((Val >> 8) | (Val << 8));
}

//---------------------------------
// Parses a dotted-quad IPv4 string into a 32-bit network-byte-order address without CRT
inline uint32_t ParseIpv4Address(const char* IpStr)
{
    if (IpStr == nullptr)
    {
        return 0x0100007FU; // 127.0.0.1 in network byte order
    }

    uint32_t Octets[4] = {}; // Parsed 4 IPv4 address octets (0..255 each)
    uint32_t Part      = 0;  // Accumulator parsing the current decimal IPv4 octet
    uint32_t Acc       = 0;  // Loop accumulator preventing dead-code elimination

    for (uint32_t i = 0; IpStr[i] != '\0'; i++) // Grid column or primary loop iteration index
    {
        char Ch = IpStr[i]; // Current ASCII character parsed from IpStr

        if (Ch >= '0' && Ch <= '9')
        {
            Acc = (Acc * 10U) + static_cast<uint32_t>(Ch - '0');
        }

        else if (Ch == '.' && Part < 3U)
        {
            Octets[Part++] = Acc & 0xFFU;
            Acc            = 0;
        }
    }

    Octets[Part] = Acc & 0xFFU;

    return (Octets[0]) | (Octets[1] << 8) | (Octets[2] << 16) | (Octets[3] << 24);
}

//---------------------------------
// Enables TCP_NODELAY and switches the socket file descriptor to non-blocking mode
inline void ConfigureLowLatencySocket(uintptr_t Sock)
{
    int32_t  NoDelay  = 1; // Integer option value (1) enabling TCP_NODELAY
    uint32_t NonBlock = 1; // Non-zero FIONBIO flag enabling non-blocking socket mode

    Win32Abi::setsockopt(Sock, Win32Abi::IpProtoTcp, Win32Abi::TcpNoDelay, reinterpret_cast<const char*>(&NoDelay), sizeof(NoDelay));
    Win32Abi::ioctlsocket(Sock, Win32Abi::FionBio, &NonBlock);
}

//---------------------------------
// Copies raw packet bytes into or out of registered ring buffers without CRT memcpy overhead
inline void CopyMemFast(void* Dst, const void* Src, uint32_t Bytes)
{
    uint8_t*       D = static_cast<uint8_t*>(Dst);       // Destination byte pointer for fast ring-buffer copy
    const uint8_t* S = static_cast<const uint8_t*>(Src); // Source byte pointer for fast ring-buffer copy

    for (uint32_t i = 0; i < Bytes; i++) // Grid column or primary loop iteration index
    {
        D[i] = S[i];
    }
}
} // namespace Win64NetInternal

#endif

#endif
