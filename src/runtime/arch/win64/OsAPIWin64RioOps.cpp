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
// Architectural Layer: Windows x64 Zero-Syscall Registered I/O (RIO) Data Path
// Purpose: Submits RIOSend/RIOReceive descriptors and polls user-space RIO completion queues with partial-transfer handling.

#ifdef _WIN32

#include "Win64NetInternal.hpp"

namespace OsAPI
{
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

        return (Win64NetInternal::g_RioTable.RIOSend(State->ReqQueue, &Buf, 1U, 0U, nullptr) != 0);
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

        return (Win64NetInternal::g_RioTable.RIOReceive(State->ReqQueue, &Buf, 1U, 0U, nullptr) != 0);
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
        Win32Abi::RioResult Res = {}; // Dequeued RIO completion result entry

        uint32_t Cnt = Win64NetInternal::g_RioTable.RIODequeueCompletion(
            State->SendCq, &Res, 1U); // Number of completion entries dequeued from RIO completion queue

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

        State->SendBytesTransferred += Res.BytesTransferred;

        if (State->SendBytesTransferred < State->SendBytesTarget)
        {
            uint32_t Rem = State->SendBytesTarget - State->SendBytesTransferred; // Remaining send bytes resubmitted via RIOSend

            Win32Abi::RioBuf Buf = {State->SendBufId, State->SendBytesTransferred,
                                    Rem}; // Registered RIO_BUF slice descriptor for remaining send bytes

            if (Win64NetInternal::g_RioTable.RIOSend(State->ReqQueue, &Buf, 1U, 0U, nullptr) == 0)
            {
                return -1;
            }

            return 0;
        }

        return 1;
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
        Win32Abi::RioResult Res = {}; // Dequeued RIO completion result entry

        uint32_t Cnt = Win64NetInternal::g_RioTable.RIODequeueCompletion(
            State->RecvCq, &Res, 1U); // Number of completion entries dequeued from RIO completion queue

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

            if (Win64NetInternal::g_RioTable.RIOReceive(State->ReqQueue, &Buf, 1U, 0U, nullptr) == 0)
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
