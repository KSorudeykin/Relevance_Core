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
// Architectural Layer: GNU/Linux x86_64 Zero-Syscall RDMA & io_uring Data Path
// Purpose: Dispatches NetRingPost/Poll operations to kernel-bypass RDMA Queue Pairs or io_uring SQPOLL fixed buffers.

#ifdef __linux__

#include "GnuLinuxNetInternal.hpp"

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

    GnuLinuxNetInternal::IoUringEndpointState* St = static_cast<GnuLinuxNetInternal::IoUringEndpointState*>(
        Endpoint->BackendState); // Internal io_uring or RDMA endpoint state structure pointer

    GnuLinuxNetInternal::CopyMemFast(Endpoint->SendBuffer, Data, Bytes);
    St->SendBytesTransferred = 0;
    St->SendBytesTarget      = Bytes;
    St->SendCompleted        = false;
    St->SendResult           = 0;

    if (St->TransportMode == GnuLinuxNetInternal::kTransportRdma)
    {
        return GnuLinuxNetInternal::RdmaPostSend(Endpoint, St, Bytes);
    }

    if (Endpoint->ZeroSyscallActive)
    {
        return GnuLinuxNetInternal::SubmitFixedSqe(St, static_cast<int>(Endpoint->Socket), IORING_OP_WRITE_FIXED, 0U, Endpoint->SendBuffer,
                                                   Bytes, GnuLinuxNetInternal::kUserDataSendTag);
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

    GnuLinuxNetInternal::IoUringEndpointState* St = static_cast<GnuLinuxNetInternal::IoUringEndpointState*>(
        Endpoint->BackendState); // Internal io_uring or RDMA endpoint state structure pointer

    St->RecvBytesTransferred = 0;
    St->RecvBytesTarget      = ExpectedBytes;
    St->RecvCompleted        = false;
    St->RecvResult           = 0;

    if (St->TransportMode == GnuLinuxNetInternal::kTransportRdma)
    {
        return GnuLinuxNetInternal::RdmaPostRecv(Endpoint, St, ExpectedBytes);
    }

    if (Endpoint->ZeroSyscallActive)
    {
        return GnuLinuxNetInternal::SubmitFixedSqe(St, static_cast<int>(Endpoint->Socket), IORING_OP_READ_FIXED, 1U, Endpoint->RecvBuffer,
                                                   ExpectedBytes, GnuLinuxNetInternal::kUserDataRecvTag);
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

    GnuLinuxNetInternal::IoUringEndpointState* St = static_cast<GnuLinuxNetInternal::IoUringEndpointState*>(
        Endpoint->BackendState); // Internal io_uring or RDMA endpoint state structure pointer

    if (St->TransportMode == GnuLinuxNetInternal::kTransportRdma)
    {
        return GnuLinuxNetInternal::RdmaPollSend(St);
    }

    if (Endpoint->ZeroSyscallActive)
    {
        GnuLinuxNetInternal::DrainCqRing(St);

        if (!St->SendCompleted)
        {
            return 0;
        }

        if (St->SendResult <= 0)
        {
            return -1;
        }

        St->SendBytesTransferred += static_cast<uint32_t>(St->SendResult);

        if (St->SendBytesTransferred < St->SendBytesTarget)
        {
            uint32_t Rem =
                St->SendBytesTarget - St->SendBytesTransferred; // Remaining send bytes submitted via fallback non-blocking socket

            St->SendCompleted = false;

            GnuLinuxNetInternal::SubmitFixedSqe
            (
                St,
                static_cast<int>(Endpoint->Socket),
                IORING_OP_WRITE_FIXED,
                0U,
                Endpoint->SendBuffer + St->SendBytesTransferred,
                Rem,
                GnuLinuxNetInternal::kUserDataSendTag
            );

                return 0;
        }

        return 1;
    }

    while (St->SendBytesTransferred < St->SendBytesTarget)
    {
        uint32_t Rem = St->SendBytesTarget - St->SendBytesTransferred; // Remaining send bytes when zero-syscall io_uring/RDMA is inactive

        int32_t Sent = NetSendNonBlocking(Endpoint->Socket, Endpoint->SendBuffer + St->SendBytesTransferred,
                                          Rem); // Byte count transmitted by non-blocking socket send call

        if (Sent > 0)
        {
            St->SendBytesTransferred += static_cast<uint32_t>(Sent);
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

    GnuLinuxNetInternal::IoUringEndpointState* St = static_cast<GnuLinuxNetInternal::IoUringEndpointState*>(
        Endpoint->BackendState); // Internal io_uring or RDMA endpoint state structure pointer

    if (St->TransportMode == GnuLinuxNetInternal::kTransportRdma)
    {
        return GnuLinuxNetInternal::RdmaPollRecv(Endpoint, St, OutBuffer, ExpectedBytes);
    }

    if (Endpoint->ZeroSyscallActive)
    {
        GnuLinuxNetInternal::DrainCqRing(St);

        if (!St->RecvCompleted)
        {
            return 0;
        }

        if (St->RecvResult <= 0)
        {
            return -1;
        }

        St->RecvBytesTransferred += static_cast<uint32_t>(St->RecvResult);

        if (St->RecvBytesTransferred < ExpectedBytes)
        {
            uint32_t Rem = ExpectedBytes - St->RecvBytesTransferred; // Remaining receive bytes drained via fallback non-blocking socket

            St->RecvCompleted = false;

            GnuLinuxNetInternal::SubmitFixedSqe
            (
                St,
                static_cast<int>(Endpoint->Socket),
                IORING_OP_READ_FIXED,
                1U,
                Endpoint->RecvBuffer + St->RecvBytesTransferred,
                Rem,
                GnuLinuxNetInternal::kUserDataRecvTag
            );

                return 0;
        }

        GnuLinuxNetInternal::CopyMemFast(OutBuffer, Endpoint->RecvBuffer, ExpectedBytes);

        return 1;
    }

    while (St->RecvBytesTransferred < ExpectedBytes)
    {
        uint32_t Rem = ExpectedBytes - St->RecvBytesTransferred; // Remaining receive bytes when zero-syscall io_uring/RDMA is inactive

        int32_t Recvd = NetRecvNonBlocking(Endpoint->Socket, Endpoint->RecvBuffer + St->RecvBytesTransferred,
                                           Rem); // Byte count received by non-blocking socket recv call

        if (Recvd > 0)
        {
            St->RecvBytesTransferred += static_cast<uint32_t>(Recvd);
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

    GnuLinuxNetInternal::CopyMemFast(OutBuffer, Endpoint->RecvBuffer, ExpectedBytes);

    return 1;
}
} // namespace OsAPI

#endif
