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
// Architectural Layer: Windows x64 Zero-Syscall Registered I/O (RIO) Ring Backend
// Purpose: Pre-locks send/receive buffers via RIORegisterBuffer and submits/reaps descriptors through user-space RIO completion queues with automatic socket fallback.

#ifdef _WIN32

#include "Win64NetInternal.hpp"

namespace
{
volatile uint32_t g_RioLoaded = 0; // Atomic once-flag guarding dynamic Winsock2 RIO extension table lookup

Win32Abi::RioExtensionFunctionTable g_RioTable = {}; // Resolved Winsock2 Registered I/O (RIO) function pointer table

//---------------------------------
// Loads the Winsock2 Registered I/O (RIO) extension function table via WSAIoctl
bool EnsureRioLoaded(uintptr_t Sock)
{
    if (__atomic_load_n(&g_RioLoaded, __ATOMIC_ACQUIRE) != 0)
    {
        return (g_RioTable.RIOSend != nullptr);
    }

    Win32Abi::Guid GuidCopy = Win32Abi::WsaIdMultipleRio; // Mutable copy of WSAID_MULTIPLE_RIO GUID passed to WSAIoctl

    uint32_t BytesRet = 0; // Output byte count populated by WSAIoctl

    int32_t Rc = Win32Abi::WSAIoctl( // Return code from WSAIoctl querying the Winsock2 RIO dispatch table
        Sock, Win32Abi::SioGetMultipleExtensionFuncPtr, &GuidCopy, sizeof(GuidCopy), &g_RioTable, sizeof(g_RioTable), &BytesRet, nullptr,
        nullptr);

    __atomic_store_n(&g_RioLoaded, 1U, __ATOMIC_RELEASE);

    return (Rc == 0 && g_RioTable.RIOSend != nullptr);
}
} // namespace

namespace OsAPI
{
//---------------------------------
// Allocates page-aligned ring buffers and initializes RDMA, io_uring SQPOLL, or RIO endpoints
bool NetRingCreate(NetSocket ConnectedSock, uint32_t MaxPacketBytes, NetRingEndpoint* OutEndpoint)
{
    if (ConnectedSock == InvalidNetSocket || OutEndpoint == nullptr || MaxPacketBytes == 0)
    {
        return false;
    }

    size_t AlignedBuf =
        (static_cast<size_t>(MaxPacketBytes) + 4095ULL) & ~4095ULL; // MaxPacketBytes rounded up to 4 KB page boundary for RIO registration

    size_t TotalArena = (2ULL * AlignedBuf) + 4096ULL; // Total page-aligned arena size: send buffer + recv buffer + 4 KB state

    uint8_t* Arena =
        static_cast<uint8_t*>(AllocNumaPages(TotalArena, 0)); // Page-aligned virtual memory arena backing send/recv ring buffers

    if (Arena == nullptr)
    {
        return false;
    }

    OutEndpoint->Socket            = ConnectedSock;
    OutEndpoint->SendBuffer        = Arena;
    OutEndpoint->RecvBuffer        = Arena + AlignedBuf;
    OutEndpoint->BufferCapacity    = static_cast<uint32_t>(AlignedBuf);
    OutEndpoint->ZeroSyscallActive = false;

    Win64NetInternal::RioEndpointState* State = reinterpret_cast<Win64NetInternal::RioEndpointState*>(
        Arena + (2ULL * AlignedBuf)); // Internal Winsock2 RIO endpoint state structure pointer

    *State = {}; // Internal Winsock2 RIO endpoint state structure pointer

    OutEndpoint->BackendState = State;

    if (!EnsureRioLoaded(ConnectedSock))
    {
        return true;
    }

    State->SendBufId = g_RioTable.RIORegisterBuffer(reinterpret_cast<char*>(OutEndpoint->SendBuffer), OutEndpoint->BufferCapacity);
    State->RecvBufId = g_RioTable.RIORegisterBuffer(reinterpret_cast<char*>(OutEndpoint->RecvBuffer), OutEndpoint->BufferCapacity);
    State->SendCq    = g_RioTable.RIOCreateCompletionQueue(16, nullptr);
    State->RecvCq    = g_RioTable.RIOCreateCompletionQueue(16, nullptr);

    if (State->SendBufId != Win32Abi::RioInvalidBufferId() && State->RecvBufId != Win32Abi::RioInvalidBufferId() &&
        State->SendCq != Win32Abi::RioInvalidCq && State->RecvCq != Win32Abi::RioInvalidCq)
    {
        State->ReqQueue = g_RioTable.RIOCreateRequestQueue(ConnectedSock, 8, 1, 8, 1, State->RecvCq, State->SendCq, nullptr);

        if (State->ReqQueue != Win32Abi::RioInvalidRq)
        {
            OutEndpoint->ZeroSyscallActive = true;
        }
    }

    return true;
}

//---------------------------------
// Deregisters memory regions, destroys ring queues, and frees page-aligned ring buffers
void NetRingDestroy(NetRingEndpoint* Endpoint)
{
    if (Endpoint == nullptr || Endpoint->SendBuffer == nullptr)
    {
        return;
    }

    Win64NetInternal::RioEndpointState* State =
        static_cast<Win64NetInternal::RioEndpointState*>(Endpoint->BackendState); // Internal Winsock2 RIO endpoint state structure pointer

    if (State != nullptr && Endpoint->ZeroSyscallActive)
    {
        if (State->SendBufId != Win32Abi::RioInvalidBufferId())
        {
            g_RioTable.RIODeregisterBuffer(State->SendBufId);
        }

        if (State->RecvBufId != Win32Abi::RioInvalidBufferId())
        {
            g_RioTable.RIODeregisterBuffer(State->RecvBufId);
        }

        if (State->SendCq != Win32Abi::RioInvalidCq)
        {
            g_RioTable.RIOCloseCompletionQueue(State->SendCq);
        }

        if (State->RecvCq != Win32Abi::RioInvalidCq)
        {
            g_RioTable.RIOCloseCompletionQueue(State->RecvCq);
        }
    }

    size_t TotalArena = (2ULL * static_cast<size_t>(Endpoint->BufferCapacity)) +
                        4096ULL; // Total byte size of the endpoint arena freed during NetRingDestroy

    FreePages(Endpoint->SendBuffer, TotalArena);

    Endpoint->SendBuffer        = nullptr;
    Endpoint->RecvBuffer        = nullptr;
    Endpoint->BackendState      = nullptr;
    Endpoint->ZeroSyscallActive = false;
}

//---------------------------------
// Copies outgoing payload into the pre-registered send buffer and posts an async ring send
bool NetRingPostSend(NetRingEndpoint* Endpoint, const void* Data, uint32_t Bytes)
{
    if (Endpoint == nullptr || Data == nullptr || Bytes > Endpoint->BufferCapacity)
    {
        return false;
    }

    Win64NetInternal::RioEndpointState* State =
        static_cast<Win64NetInternal::RioEndpointState*>(Endpoint->BackendState); // Internal Winsock2 RIO endpoint state structure pointer

    Win64NetInternal::CopyMemFast(Endpoint->SendBuffer, Data, Bytes);
    State->SendBytesTransferred = 0;
    State->SendBytesTarget      = Bytes;

    if (Endpoint->ZeroSyscallActive)
    {
        Win32Abi::RioBuf Buf = {State->SendBufId, 0U, Bytes}; // Registered RIO_BUF slice descriptor passed to RIOSend

        return (g_RioTable.RIOSend(State->ReqQueue, &Buf, 1U, 0U, nullptr) != 0);
    }

    return true;
}

//---------------------------------
// Posts an asynchronous ring receive request into the pre-registered receive buffer
bool NetRingPostRecv(NetRingEndpoint* Endpoint, uint32_t ExpectedBytes)
{
    if (Endpoint == nullptr || ExpectedBytes > Endpoint->BufferCapacity)
    {
        return false;
    }

    Win64NetInternal::RioEndpointState* State =
        static_cast<Win64NetInternal::RioEndpointState*>(Endpoint->BackendState); // Internal Winsock2 RIO endpoint state structure pointer

    State->RecvBytesTransferred = 0;
    State->RecvBytesTarget      = ExpectedBytes;

    if (Endpoint->ZeroSyscallActive)
    {
        Win32Abi::RioBuf Buf = {State->RecvBufId, 0U, ExpectedBytes}; // Registered RIO_BUF slice descriptor passed to RIOReceive

        return (g_RioTable.RIOReceive(State->ReqQueue, &Buf, 1U, 0U, nullptr) != 0);
    }

    return true;
}

//---------------------------------
// Polls user-space completion queue for send completion without entering the OS kernel
int32_t NetRingPollSend(NetRingEndpoint* Endpoint)
{
    if (Endpoint == nullptr)
    {
        return -1;
    }

    Win64NetInternal::RioEndpointState* State =
        static_cast<Win64NetInternal::RioEndpointState*>(Endpoint->BackendState); // Internal Winsock2 RIO endpoint state structure pointer

    if (Endpoint->ZeroSyscallActive)
    {
        Win32Abi::RioResult Res = {}; // Cell-centered Pressure-Poisson residual before restriction

        uint32_t Cnt =
            g_RioTable.RIODequeueCompletion(State->SendCq, &Res, 1U); // Number of completion entries dequeued from RIO completion queue

        if (Cnt == Win32Abi::RioCorruptCq)
        {
            return -1;
        }

        if (Cnt == 0U)
        {
            return 0;
        }

        return (Res.Status == 0) ? 1 : -1;
    }

    while (State->SendBytesTransferred < State->SendBytesTarget)
    {
        uint32_t Rem =
            State->SendBytesTarget - State->SendBytesTransferred; // Remaining send bytes transmitted via fallback non-blocking socket

        int32_t Sent = NetSendNonBlocking(Endpoint->Socket, Endpoint->SendBuffer + State->SendBytesTransferred,
                                          Rem); // Byte count transmitted by non-blocking socket send call

        if (Sent > 0)
        {
            State->SendBytesTransferred += static_cast<uint32_t>(Sent);
        }

        else if (Sent == 0)
        {
            return 0;
        }

        else
        {
            return -1;
        }
    }

    return 1;
}

//---------------------------------
// Polls user-space completion queue for receive completion and copies bytes to OutBuffer
int32_t NetRingPollRecv(NetRingEndpoint* Endpoint, void* OutBuffer, uint32_t ExpectedBytes)
{
    if (Endpoint == nullptr || OutBuffer == nullptr)
    {
        return -1;
    }

    Win64NetInternal::RioEndpointState* State =
        static_cast<Win64NetInternal::RioEndpointState*>(Endpoint->BackendState); // Internal Winsock2 RIO endpoint state structure pointer

    if (Endpoint->ZeroSyscallActive)
    {
        Win32Abi::RioResult Res = {}; // Cell-centered Pressure-Poisson residual before restriction

        uint32_t Cnt =
            g_RioTable.RIODequeueCompletion(State->RecvCq, &Res, 1U); // Number of completion entries dequeued from RIO completion queue

        if (Cnt == Win32Abi::RioCorruptCq)
        {
            return -1;
        }

        if (Cnt == 0U)
        {
            return 0;
        }

        if (Res.Status != 0)
        {
            return -1;
        }

        State->RecvBytesTransferred += Res.BytesTransferred;

        if (State->RecvBytesTransferred < ExpectedBytes)
        {
            uint32_t Rem = ExpectedBytes - State->RecvBytesTransferred; // Remaining receive bytes requested via RIOReceive

            Win32Abi::RioBuf Buf = {State->RecvBufId, State->RecvBytesTransferred,
                                    Rem}; // Registered RIO_BUF slice descriptor for remaining receive bytes

            if (g_RioTable.RIOReceive(State->ReqQueue, &Buf, 1U, 0U, nullptr) == 0)
            {
                return -1;
            }

            return 0;
        }

        Win64NetInternal::CopyMemFast(OutBuffer, Endpoint->RecvBuffer, ExpectedBytes);

        return 1;
    }

    while (State->RecvBytesTransferred < ExpectedBytes)
    {
        uint32_t Rem = ExpectedBytes - State->RecvBytesTransferred; // Remaining receive bytes drained via fallback non-blocking socket

        int32_t Recvd = NetRecvNonBlocking(Endpoint->Socket, Endpoint->RecvBuffer + State->RecvBytesTransferred,
                                           Rem); // Byte count received by non-blocking socket recv call

        if (Recvd > 0)
        {
            State->RecvBytesTransferred += static_cast<uint32_t>(Recvd);
        }

        else if (Recvd == 0)
        {
            return 0;
        }

        else
        {
            return -1;
        }
    }

    Win64NetInternal::CopyMemFast(OutBuffer, Endpoint->RecvBuffer, ExpectedBytes);

    return 1;
}

} // namespace OsAPI

#endif
