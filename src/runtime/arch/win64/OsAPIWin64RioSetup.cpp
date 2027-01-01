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
// Architectural Layer: Windows x64 Registered I/O (RIO) Table Loader & Ring Setup
// Purpose: Loads the Winsock2 RIO extension table via WSAIoctl, registers pinned buffers, and creates/destroys RIO queues.

#ifdef _WIN32

#include "Win64NetInternal.hpp"

namespace Win64NetInternal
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
} // namespace Win64NetInternal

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

    if (!Win64NetInternal::EnsureRioLoaded(ConnectedSock))
    {
        return true;
    }

    State->SendBufId =
        Win64NetInternal::g_RioTable.RIORegisterBuffer(reinterpret_cast<char*>(OutEndpoint->SendBuffer), OutEndpoint->BufferCapacity);
    State->RecvBufId =
        Win64NetInternal::g_RioTable.RIORegisterBuffer(reinterpret_cast<char*>(OutEndpoint->RecvBuffer), OutEndpoint->BufferCapacity);
    State->SendCq = Win64NetInternal::g_RioTable.RIOCreateCompletionQueue(16, nullptr);
    State->RecvCq = Win64NetInternal::g_RioTable.RIOCreateCompletionQueue(16, nullptr);

    if (State->SendBufId != Win32Abi::RioInvalidBufferId() && State->RecvBufId != Win32Abi::RioInvalidBufferId() &&
        State->SendCq != Win32Abi::RioInvalidCq && State->RecvCq != Win32Abi::RioInvalidCq)
    {
        uint32_t DisableNonBlock = 0U; // Clear FIONBIO so Winsock2 RIO queues descriptors without WSAEWOULDBLOCK

        Win32Abi::ioctlsocket(ConnectedSock, Win32Abi::FionBio, &DisableNonBlock);

        State->ReqQueue =
            Win64NetInternal::g_RioTable.RIOCreateRequestQueue(ConnectedSock, 8, 1, 8, 1, State->RecvCq, State->SendCq, nullptr);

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
            Win64NetInternal::g_RioTable.RIODeregisterBuffer(State->SendBufId);
        }

        if (State->RecvBufId != Win32Abi::RioInvalidBufferId())
        {
            Win64NetInternal::g_RioTable.RIODeregisterBuffer(State->RecvBufId);
        }

        if (State->SendCq != Win32Abi::RioInvalidCq)
        {
            Win64NetInternal::g_RioTable.RIOCloseCompletionQueue(State->SendCq);
        }

        if (State->RecvCq != Win32Abi::RioInvalidCq)
        {
            Win64NetInternal::g_RioTable.RIOCloseCompletionQueue(State->RecvCq);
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
} // namespace OsAPI

#endif
