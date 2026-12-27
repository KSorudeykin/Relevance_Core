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
// Architectural Layer: GNU/Linux x86_64 RDMA-First + io_uring SQPOLL Ring Setup & Teardown
// Purpose: Attempts kernel-bypass InfiniBand/RoCEv2 RDMA first and falls back transparently to io_uring SQPOLL fixed-buffer rings.

#ifdef __linux__

#include "GnuLinuxNetInternal.hpp"
#include <sys/mman.h>
#include <sys/uio.h>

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
        (static_cast<size_t>(MaxPacketBytes) + 4095ULL) & ~4095ULL; // MaxPacketBytes rounded up to 4 KB page boundary for DMA alignment

    size_t TotalArena = (2ULL * AlignedBuf) + 4096ULL; // Total mmap arena size: send buffer + recv buffer + 4 KB state page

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

    GnuLinuxNetInternal::IoUringEndpointState* St = reinterpret_cast<GnuLinuxNetInternal::IoUringEndpointState*>(
        Arena + (2ULL * AlignedBuf)); // Internal io_uring or RDMA endpoint state structure pointer

    *St = {}; // Internal io_uring or RDMA endpoint state structure pointer

    St->TransportMode         = GnuLinuxNetInternal::kTransportIoUring;
    St->RingFd                = -1;
    OutEndpoint->BackendState = St;

    // 1. Prefer Kernel-Bypass RDMA (InfiniBand / RoCEv2) when HCA hardware is active
    if (GnuLinuxNetInternal::TryCreateRdmaEndpoint(ConnectedSock, OutEndpoint, St))
    {
        return true;
    }

    // 2. Fallback to io_uring SQPOLL fixed-buffer ring
    struct io_uring_params Params = {}; // Kernel io_uring_params configuration structure

    Params.flags          = IORING_SETUP_SQPOLL;
    Params.sq_thread_idle = 2000;

    int RingFd = static_cast<int>(syscall(__NR_io_uring_setup, 16U, &Params)); // Kernel io_uring file descriptor returned by io_uring_setup

    if (RingFd < 0)
    {
        return true;
    }

    size_t SqRingSize = Params.sq_off.array + (Params.sq_entries * sizeof(uint32_t));           // Byte size of SqRing buffer or structure
    size_t CqRingSize = Params.cq_off.cqes + (Params.cq_entries * sizeof(struct io_uring_cqe)); // Byte size of CqRing buffer or structure

    size_t RingMapSz = (SqRingSize > CqRingSize) ? SqRingSize : CqRingSize; // Maximum of SqRingSize and CqRingSize for single-mmap io_uring setup

    void* RingPtr = mmap(nullptr, RingMapSz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, RingFd,
                         IORING_OFF_SQ_RING); // Memory-mapped base pointer for io_uring ring region

    void* SqePtr = mmap(nullptr, Params.sq_entries * sizeof(struct io_uring_sqe), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, RingFd,
                        IORING_OFF_SQES); // Memory-mapped base pointer for io_uring SQE array

    if (RingPtr == MAP_FAILED || SqePtr == MAP_FAILED)
    {
        if (RingPtr != MAP_FAILED)
        {
            munmap(RingPtr, RingMapSz);
        }

        if (SqePtr != MAP_FAILED)
        {
            munmap(SqePtr, Params.sq_entries * sizeof(struct io_uring_sqe));
        }

        close(RingFd);

        return true;
    }

    // Composite iovec type definition
    struct iovec RegBufs[2] = {{OutEndpoint->SendBuffer, AlignedBuf},
                               {OutEndpoint->RecvBuffer, AlignedBuf}}; // Array of iovec descriptors registered with io_uring

    if (syscall(__NR_io_uring_register, RingFd, IORING_REGISTER_BUFFERS, RegBufs, 2U) != 0)
    {
        munmap(RingPtr, RingMapSz);
        munmap(SqePtr, Params.sq_entries * sizeof(struct io_uring_sqe));

        close(RingFd);

        return true;
    }

    uint8_t* Base = static_cast<uint8_t*>(RingPtr); // Byte-granular base pointer to mapped io_uring ring

    St->RingFd     = RingFd;
    St->SqRingPtr  = Base;
    St->SqRingSize = RingMapSz;
    St->Sqes       = static_cast<struct io_uring_sqe*>(SqePtr);
    St->SqesSize   = Params.sq_entries * sizeof(struct io_uring_sqe);

    St->SqHead  = reinterpret_cast<uint32_t*>(Base + Params.sq_off.head);
    St->SqTail  = reinterpret_cast<uint32_t*>(Base + Params.sq_off.tail);
    St->SqMask  = reinterpret_cast<uint32_t*>(Base + Params.sq_off.ring_mask);
    St->SqFlags = reinterpret_cast<uint32_t*>(Base + Params.sq_off.flags);
    St->SqArray = reinterpret_cast<uint32_t*>(Base + Params.sq_off.array);

    St->CqHead = reinterpret_cast<uint32_t*>(Base + Params.cq_off.head);
    St->CqTail = reinterpret_cast<uint32_t*>(Base + Params.cq_off.tail);
    St->CqMask = reinterpret_cast<uint32_t*>(Base + Params.cq_off.ring_mask);
    St->Cqes   = reinterpret_cast<struct io_uring_cqe*>(Base + Params.cq_off.cqes);

    OutEndpoint->ZeroSyscallActive = true;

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

    GnuLinuxNetInternal::IoUringEndpointState* St = static_cast<GnuLinuxNetInternal::IoUringEndpointState*>(
        Endpoint->BackendState); // Internal io_uring or RDMA endpoint state structure pointer

    if (St != nullptr)
    {
        if (St->TransportMode == GnuLinuxNetInternal::kTransportRdma)
        {
            GnuLinuxNetInternal::DestroyRdmaEndpoint(St);
        }

        else if (St->RingFd >= 0)
        {
            syscall(__NR_io_uring_register, St->RingFd, IORING_UNREGISTER_BUFFERS, nullptr, 0U);

            if (St->SqRingPtr != nullptr)
            {
                munmap(St->SqRingPtr, St->SqRingSize);
            }

            if (St->Sqes != nullptr)
            {
                munmap(St->Sqes, St->SqesSize);
            }

            close(St->RingFd);
        }
    }

    size_t TotalArena = (2ULL * static_cast<size_t>(Endpoint->BufferCapacity)) +
                        4096ULL; // Total byte size of the endpoint arena unmapped during NetRingDestroy

    FreePages(Endpoint->SendBuffer, TotalArena);

    Endpoint->SendBuffer        = nullptr;
    Endpoint->RecvBuffer        = nullptr;
    Endpoint->BackendState      = nullptr;
    Endpoint->ZeroSyscallActive = false;
}
} // namespace OsAPI

#endif
