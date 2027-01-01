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
// Architectural Layer: Zero-Syscall Cooperative Network Ring Channel
// Purpose: Wraps OsAPI::NetRingEndpoint (RIO on Win64 / io_uring SQPOLL on GNU/Linux) for async overlapped cluster messaging.

#ifndef NET_RING_CHANNEL_HPP
#define NET_RING_CHANNEL_HPP

#include "SchedulerEngine.hpp"

// Typed zero-syscall cooperative network channel backed by RDMA, io_uring, or RIO
template <typename ItemType> class NetRingChannel
{
private:
    OsAPI::NetRingEndpoint Endpoint;     // Underlying zero-syscall RDMA, io_uring, or RIO endpoint state
    bool                   OwnsEndpoint; // True if this channel owns Endpoint and must destroy it on Close

public:
    //---------------------------------
    // Creates a zero-syscall NetRingEndpoint (RDMA / io_uring / RIO) over a connected socket
    bool InitializeRing(OsAPI::NetSocket ConnectedSock)
    {
        this->Endpoint     = {};
        this->OwnsEndpoint = true;

        return OsAPI::NetRingCreate(ConnectedSock, sizeof(ItemType), &this->Endpoint);
    }

    //---------------------------------
    // Attaches an existing shared NetRingEndpoint to this typed channel without taking ownership
    void AttachEndpoint(const OsAPI::NetRingEndpoint& SharedEndpoint)
    {
        this->Endpoint     = SharedEndpoint;
        this->OwnsEndpoint = false;
    }

    //---------------------------------
    // Closes the channel or ring endpoint and signals peer waiters to drain and exit
    void Close()
    {
        if (this->OwnsEndpoint && this->Endpoint.SendBuffer != nullptr)
        {
            OsAPI::NetSocket Sock = this->Endpoint.Socket; // Non-blocking TCP socket descriptor or handle

            OsAPI::NetRingDestroy(&this->Endpoint);
            OsAPI::NetCloseSocket(Sock);
            this->OwnsEndpoint = false;
        }
    }

    //---------------------------------
    // Initiates a non-blocking zero-syscall network send of exact byte length ActiveBytes
    bool PostSendBytesAsync(const ItemType& Value, uint32_t ActiveBytes)
    {
        return OsAPI::NetRingPostSend(&this->Endpoint, &Value, ActiveBytes);
    }

    //---------------------------------
    // Posts a non-blocking zero-syscall receive descriptor expecting exact byte length ExpectedBytes
    bool PostRecvBytesAsync(uint32_t ExpectedBytes)
    {
        return OsAPI::NetRingPostRecv(&this->Endpoint, ExpectedBytes);
    }

    //---------------------------------
    // Initiates a non-blocking zero-syscall network send so computation can overlap
    bool PostSendAsync(const ItemType& Value)
    {
        return OsAPI::NetRingPostSend(&this->Endpoint, &Value, sizeof(ItemType));
    }

    //---------------------------------
    // Posts a non-blocking zero-syscall receive descriptor into the network completion ring
    bool PostRecvAsync()
    {
        return OsAPI::NetRingPostRecv(&this->Endpoint, sizeof(ItemType));
    }

    //---------------------------------
    // Cooperatively polls the send completion queue until transfer finishes, yielding at Safepoints
    bool WaitSendComplete()
    {
        while (true)
        {
            int32_t Status =
                OsAPI::NetRingPollSend(&this->Endpoint); // Non-blocking ring completion poll status (>0 done, 0 pending, <0 error)

            if (Status > 0)
            {
                return true;
            }

            if (Status < 0)
            {
                return false;
            }

            SchedulerEngine::Safepoint();

            OsAPI::YieldHardwareThread();
        }
    }

    //---------------------------------
    // Cooperatively polls the receive completion queue until ExpectedBytes arrives
    bool WaitRecvBytesComplete(ItemType* OutValue, uint32_t ExpectedBytes)
    {
        while (true)
        {
            int32_t Status = OsAPI::NetRingPollRecv(
                &this->Endpoint, OutValue, ExpectedBytes); // Non-blocking ring completion poll status (>0 done, 0 pending, <0 error)

            if (Status > 0)
            {
                return true;
            }

            if (Status < 0)
            {
                return false;
            }

            SchedulerEngine::Safepoint();

            OsAPI::YieldHardwareThread();
        }
    }

    //---------------------------------
    // Cooperatively polls the receive completion queue until the expected packet arrives
    bool WaitRecvComplete(ItemType* OutValue)
    {
        return this->WaitRecvBytesComplete(OutValue, sizeof(ItemType));
    }

    //---------------------------------
    // Sends a typed item across the channel, parking or polling cooperatively until accepted
    bool Send(const ItemType& Value)
    {
        return this->PostSendAsync(Value) && this->WaitSendComplete();
    }

    //---------------------------------
    // Receives the next typed item from the channel, returning false when closed and drained
    bool Receive(ItemType* OutValue)
    {
        return this->PostRecvAsync() && this->WaitRecvComplete(OutValue);
    }
};

#endif
