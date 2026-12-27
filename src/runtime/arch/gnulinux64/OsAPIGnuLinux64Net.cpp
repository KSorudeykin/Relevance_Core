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
// Architectural Layer: GNU/Linux x86_64 Non-Blocking POSIX TCP Transport
// Purpose: Implements SOCK_NONBLOCK TCP listen, accept4, connect, send, and recv operations with 1024-entry listen backlogs.

#ifdef __linux__

#include "GnuLinuxNetInternal.hpp"
#include <arpa/inet.h>
#include <errno.h>

namespace OsAPI
{
//---------------------------------
// Initializes the OS networking subsystem (Winsock2 WSAStartup on Windows, no-op on Linux)
bool NetInitialize()
{
    return true;
}

//---------------------------------
// Creates a non-blocking SO_REUSEADDR TCP listening socket with a 1024-connection backlog
NetSocket NetListenTcp(uint16_t Port)
{
    int Fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP); // POSIX file or socket descriptor

    if (Fd < 0)
    {
        return InvalidNetSocket;
    }

    int Reuse = 1; // Socket option value (1) enabling SO_REUSEADDR on listening socket

    setsockopt(Fd, SOL_SOCKET, SO_REUSEADDR, &Reuse, sizeof(Reuse));

    struct sockaddr_in Addr = {}; // Integer virtual address of user heap pointer

    Addr.sin_family      = AF_INET;
    Addr.sin_port        = htons(Port);
    Addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(Fd, reinterpret_cast<struct sockaddr*>(&Addr), sizeof(Addr)) != 0 || listen(Fd, 1024) != 0)
    {
        close(Fd);

        return InvalidNetSocket;
    }

    return static_cast<NetSocket>(Fd);
}

//---------------------------------
// Polls a non-blocking listening socket up to TimeoutMs for an incoming peer connection
NetSocket NetAcceptConnected(NetSocket ListenSock, uint32_t TimeoutMs)
{
    if (ListenSock == InvalidNetSocket)
    {
        return InvalidNetSocket;
    }

    int ListenFd = static_cast<int>(ListenSock); // Non-blocking TCP listening socket file descriptor

    uint64_t Deadline =
        GetMonotonicMicroseconds() + (static_cast<uint64_t>(TimeoutMs) * 1000ULL); // Monotonic timeout expiration deadline in microseconds

    while (true)
    {
        struct sockaddr_in PeerAddr = {}; // Socket address structure populated with accepted remote peer endpoint

        socklen_t AddrLen = sizeof(PeerAddr); // Byte length of peer sockaddr_in address structure

        int ClientFd = accept4(ListenFd, reinterpret_cast<struct sockaddr*>(&PeerAddr), &AddrLen,
                               SOCK_CLOEXEC); // Accepted client-side TCP socket file descriptor

        if (ClientFd >= 0)
        {
            GnuLinuxNetInternal::ConfigureLowLatencySocket(ClientFd);

            return static_cast<NetSocket>(ClientFd);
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
    struct sockaddr_in Addr = {}; // Integer virtual address of user heap pointer

    Addr.sin_family = AF_INET;
    Addr.sin_port   = htons(Port);
    inet_pton(AF_INET, (IpAddress != nullptr) ? IpAddress : "127.0.0.1", &Addr.sin_addr);

    uint64_t Deadline =
        GetMonotonicMicroseconds() + (static_cast<uint64_t>(TimeoutMs) * 1000ULL); // Monotonic timeout expiration deadline in microseconds

    while (true)
    {
        int Fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP); // POSIX file or socket descriptor

        if (Fd < 0)
        {
            return InvalidNetSocket;
        }

        if (connect(Fd, reinterpret_cast<struct sockaddr*>(&Addr), sizeof(Addr)) == 0)
        {
            GnuLinuxNetInternal::ConfigureLowLatencySocket(Fd);

            return static_cast<NetSocket>(Fd);
        }

        close(Fd);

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

    ssize_t Sent =
        send(static_cast<int>(Sock), Data, Bytes, MSG_DONTWAIT | MSG_NOSIGNAL); // Byte count transmitted by non-blocking socket send call

    if (Sent >= 0)
    {
        return static_cast<int32_t>(Sent);
    }

    return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
}

//---------------------------------
// Performs a single non-blocking socket receive returning bytes read, 0 if empty, or -1 on EOF
int32_t NetRecvNonBlocking(NetSocket Sock, void* Buffer, uint32_t Bytes)
{
    if (Sock == InvalidNetSocket || Buffer == nullptr || Bytes == 0)
    {
        return -1;
    }

    ssize_t Recvd = recv(static_cast<int>(Sock), Buffer, Bytes, MSG_DONTWAIT); // Byte count received by non-blocking socket recv call

    if (Recvd > 0)
    {
        return static_cast<int32_t>(Recvd);
    }

    if (Recvd == 0)
    {
        return -1;
    }

    return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
}

//---------------------------------
// Closes an active TCP socket descriptor or Winsock2 handle
void NetCloseSocket(NetSocket Sock)
{
    if (Sock != InvalidNetSocket)
    {
        close(static_cast<int>(Sock));
    }
}
} // namespace OsAPI

#endif
