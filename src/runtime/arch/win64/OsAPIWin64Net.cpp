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
// Architectural Layer: Windows x64 Non-Blocking Winsock2 TCP Transport
// Purpose: Implements non-blocking TCP listen, accept, connect, send, and recv operations with 1024-entry listen backlogs for cluster communication.

#ifdef _WIN32

#include "Win64NetInternal.hpp"

namespace
{
volatile uint32_t g_WsaInitialized = 0; // Atomic once-flag guarding Winsock2 WSAStartup initialization
}


namespace OsAPI
{
//---------------------------------
// Initializes the OS networking subsystem (Winsock2 WSAStartup on Windows, no-op on Linux)
bool NetInitialize()
{
    if (__atomic_load_n(&g_WsaInitialized, __ATOMIC_ACQUIRE) != 0)
    {
        return true;
    }

    Win32Abi::WsaDataBlock Data = {}; // Winsock2 WSADATA initialization block populated by WSAStartup(0x0202)

    if (Win32Abi::WSAStartup(0x0202U, &Data) != 0)
    {
        return false;
    }

    __atomic_store_n(&g_WsaInitialized, 1U, __ATOMIC_RELEASE);

    return true;
}

//---------------------------------
// Creates a non-blocking SO_REUSEADDR TCP listening socket with a 1024-connection backlog
NetSocket NetListenTcp(uint16_t Port)
{
    if (!NetInitialize())
    {
        return InvalidNetSocket;
    }

    uintptr_t Sock = Win32Abi::WSASocketW( // Non-blocking TCP socket descriptor or Winsock2 handle
        Win32Abi::AfInet, Win32Abi::SockStream, Win32Abi::IpProtoTcp, nullptr, 0,
        Win32Abi::WsaFlagOverlapped | Win32Abi::WsaFlagRegisteredIo);

    if (Sock == InvalidNetSocket)
    {
        return InvalidNetSocket;
    }

    int32_t Reuse = 1; // Integer option value (1) enabling SO_REUSEADDR on listening socket

    Win32Abi::setsockopt(Sock, Win32Abi::SolSocket, Win32Abi::SoReuseAddr, reinterpret_cast<const char*>(&Reuse), sizeof(Reuse));

    uint32_t NonBlock = 1; // Non-zero ioctlsocket FIONBIO flag enabling non-blocking mode

    Win32Abi::ioctlsocket(Sock, Win32Abi::FionBio, &NonBlock);

    Win32Abi::SockAddrIn Addr = {}; // Socket address structure or numeric memory address

    Addr.sin_family = static_cast<int16_t>(Win32Abi::AfInet);
    Addr.sin_port   = Win64NetInternal::HostToNet16(Port);
    Addr.sin_addr   = 0U; // INADDR_ANY for VNet / Cluster deployment

    if (Win32Abi::bind(Sock, &Addr, sizeof(Addr)) != 0 || Win32Abi::listen(Sock, 1024) != 0)
    {
        Win32Abi::closesocket(Sock);

        return InvalidNetSocket;
    }

    return Sock;
}

//---------------------------------
// Polls a non-blocking listening socket up to TimeoutMs for an incoming peer connection
NetSocket NetAcceptConnected(NetSocket ListenSock, uint32_t TimeoutMs)
{
    if (ListenSock == InvalidNetSocket)
    {
        return InvalidNetSocket;
    }

    uint64_t Deadline =
        GetMonotonicMicroseconds() + (static_cast<uint64_t>(TimeoutMs) * 1000ULL); // Monotonic timeout expiration deadline in microseconds

    while (true)
    {
        Win32Abi::SockAddrIn PeerAddr = {}; // Remote peer IPv4 address populated by accept()

        int32_t   AddrLen = sizeof(PeerAddr);                                  // Byte length of peer sockaddr_in address structure
        uintptr_t Client  = Win32Abi::accept(ListenSock, &PeerAddr, &AddrLen); // Accepted client Winsock2 socket descriptor

        if (Client != InvalidNetSocket)
        {
            Win64NetInternal::ConfigureLowLatencySocket(Client);

            return Client;
        }

        if (GetMonotonicMicroseconds() >= Deadline)
        {
            return InvalidNetSocket;
        }

        SleepMilliseconds(1);
    }
}

//---------------------------------
// Connects to a remote TCP peer IPv4 address and port with retry polling up to TimeoutMs
NetSocket NetConnectTcp(const char* IpAddress, uint16_t Port, uint32_t TimeoutMs)
{
    if (!NetInitialize())
    {
        return InvalidNetSocket;
    }

    Win32Abi::SockAddrIn Addr = {}; // Socket address structure or numeric memory address

    Addr.sin_family = static_cast<int16_t>(Win32Abi::AfInet);
    Addr.sin_port   = Win64NetInternal::HostToNet16(Port);
    Addr.sin_addr   = Win64NetInternal::ParseIpv4Address(IpAddress);

    uint64_t Deadline =
        GetMonotonicMicroseconds() + (static_cast<uint64_t>(TimeoutMs) * 1000ULL); // Monotonic timeout expiration deadline in microseconds

    while (true)
    {
        uintptr_t Sock = Win32Abi::WSASocketW( // Non-blocking TCP socket descriptor or Winsock2 handle
            Win32Abi::AfInet, Win32Abi::SockStream, Win32Abi::IpProtoTcp, nullptr, 0,
            Win32Abi::WsaFlagOverlapped | Win32Abi::WsaFlagRegisteredIo);

        if (Sock == InvalidNetSocket)
        {
            return InvalidNetSocket;
        }

        if (Win32Abi::connect(Sock, &Addr, sizeof(Addr)) == 0)
        {
            Win64NetInternal::ConfigureLowLatencySocket(Sock);

            return Sock;
        }

        Win32Abi::closesocket(Sock);

        if (GetMonotonicMicroseconds() >= Deadline)
        {
            return InvalidNetSocket;
        }

        SleepMilliseconds(2);
    }
}

//---------------------------------
// Performs a single non-blocking socket send returning bytes sent, 0 if full, or -1 on error
int32_t NetSendNonBlocking(NetSocket Sock, const void* Data, uint32_t Bytes)
{
    if (Sock == InvalidNetSocket || Data == nullptr || Bytes == 0)
    {
        return -1;
    }

    int32_t Sent = Win32Abi::send(Sock, static_cast<const char*>(Data), static_cast<int32_t>(Bytes),
                                  0); // Byte count transmitted by non-blocking socket send call

    if (Sent >= 0)
    {
        return Sent;
    }

    uint32_t Err = static_cast<uint32_t>(Win32Abi::WSAGetLastError()); // Last Winsock2 error code retrieved via WSAGetLastError()

    return (Err == Win32Abi::WsaeWouldBlock) ? 0 : -1;
}

//---------------------------------
// Performs a single non-blocking socket receive returning bytes read, 0 if empty, or -1 on EOF
int32_t NetRecvNonBlocking(NetSocket Sock, void* Buffer, uint32_t Bytes)
{
    if (Sock == InvalidNetSocket || Buffer == nullptr || Bytes == 0)
    {
        return -1;
    }

    int32_t Recvd = Win32Abi::recv(Sock, static_cast<char*>(Buffer), static_cast<int32_t>(Bytes),
                                   0); // Byte count received by non-blocking socket recv call

    if (Recvd > 0)
    {
        return Recvd;
    }

    if (Recvd == 0)
    {
        return -1;
    }

    uint32_t Err = static_cast<uint32_t>(Win32Abi::WSAGetLastError()); // Last Winsock2 error code retrieved via WSAGetLastError()

    return (Err == Win32Abi::WsaeWouldBlock) ? 0 : -1;
}

//---------------------------------
// Closes an active TCP socket descriptor or Winsock2 handle
void NetCloseSocket(NetSocket Sock)
{
    if (Sock != InvalidNetSocket)
    {
        Win32Abi::closesocket(Sock);
    }
}
} // namespace OsAPI

#endif
