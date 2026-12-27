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
// Architectural Layer: GNU/Linux x86_64 io_uring & RDMA Internal Ring Helpers
// Purpose: Encapsulates memory-mapped SQ/CQ ring pointers, RDMA Queue Pair state, and transport dispatch helpers.

#ifndef GNULINUX_NET_INTERNAL_HPP
#define GNULINUX_NET_INTERNAL_HPP

#include "OsAPI.hpp"
#include "GnuLinuxRdmaABI.hpp"

#ifdef __linux__

#include <fcntl.h>
#include <linux/io_uring.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef __NR_io_uring_setup
#define __NR_io_uring_setup 425
#endif
#ifndef __NR_io_uring_enter
#define __NR_io_uring_enter 426
#endif
#ifndef __NR_io_uring_register
#define __NR_io_uring_register 427
#endif

namespace GnuLinuxNetInternal
{
constexpr uint64_t kUserDataSendTag  = 0x11110000ULL; // 64-bit SQE user_data tag identifying asynchronous send completions
constexpr uint64_t kUserDataRecvTag  = 0x22220000ULL; // 64-bit SQE user_data tag identifying asynchronous receive completions
constexpr uint32_t kTransportIoUring = 1U;            // Transport mode constant selecting kernel io_uring SQPOLL ring I/O
constexpr uint32_t kTransportRdma    = 2U;            // Transport mode constant selecting InfiniBand/RoCEv2 RDMA verbs

// Per-endpoint InfiniBand/RoCEv2 context, protection domain, MRs, CQs, and QP
struct RdmaEndpointState
{
    RdmaAbi::ibv_context* Ctx;               // Open libibverbs HCA device context pointer
    RdmaAbi::ibv_pd*      Pd;                // InfiniBand Protection Domain isolating registered memory regions
    RdmaAbi::ibv_mr*      SendMr;            // Pinned Memory Region handle for zero-copy RDMA send buffer
    RdmaAbi::ibv_mr*      RecvMr;            // Pinned Memory Region handle for zero-copy RDMA receive buffer
    RdmaAbi::ibv_cq*      SendCq;            // RDMA Send Completion Queue polled directly in user space
    RdmaAbi::ibv_cq*      RecvCq;            // RDMA Receive Completion Queue polled directly in user space
    RdmaAbi::ibv_qp*      Qp;                // Reliable Connected (RC) RDMA Queue Pair handle
    uint32_t              RecvExpectedBytes; // Byte length expected by the currently posted RDMA receive WR
};

// Memory-mapped io_uring SQ/CQ ring pointers and RDMA transport state
struct IoUringEndpointState
{
    uint32_t             TransportMode;        // Active zero-syscall transport mode (kTransportIoUring or kTransportRdma)
    RdmaEndpointState    Rdma;                 // Embedded RDMA endpoint state used when kTransportRdma is active
    int                  RingFd;               // Kernel io_uring file descriptor returned by io_uring_setup
    uint8_t*             SqRingPtr;            // Memory-mapped base pointer to the io_uring submission/completion ring
    size_t               SqRingSize;           // Total mmap byte length of the io_uring ring region
    struct io_uring_sqe* Sqes;                 // Memory-mapped io_uring Submission Queue Entry array
    size_t               SqesSize;             // Total mmap byte length of the io_uring SQE array
    uint32_t*            SqHead;               // Kernel-updated atomic consumer head index of the Submission Queue
    uint32_t*            SqTail;               // User-space atomic producer tail index of the Submission Queue
    uint32_t*            SqMask;               // Bitmask (ring_entries - 1) wrapping Submission Queue indices
    uint32_t*            SqFlags;              // Kernel atomic SQ flags pointer (checked for IORING_SQ_NEED_WAKEUP)
    uint32_t*            SqArray;              // Submission Queue indirection array mapping ring slots to SQE indices
    uint32_t*            CqHead;               // User-space atomic consumer head index of the Completion Queue
    uint32_t*            CqTail;               // Kernel-updated atomic producer tail index of the Completion Queue
    uint32_t*            CqMask;               // Bitmask (ring_entries - 1) wrapping Completion Queue indices
    struct io_uring_cqe* Cqes;                 // Memory-mapped io_uring Completion Queue Entry array
    bool                 SendCompleted;        // True once the active io_uring send SQE has produced a CQE
    int32_t              SendResult;           // Byte count or negative errno returned by the send CQE
    bool                 RecvCompleted;        // True once the active io_uring receive SQE has produced a CQE
    int32_t              RecvResult;           // Byte count or negative errno returned by the receive CQE
    uint32_t             SendBytesTransferred; // Cumulative bytes transmitted across partial send completions
    uint32_t             SendBytesTarget;      // Total payload byte count requested for the active send transfer
    uint32_t             RecvBytesTransferred; // Cumulative bytes received across partial receive completions
    uint32_t             RecvBytesTarget;      // Total payload byte count expected for the active receive transfer
};

//---------------------------------
// Dynamic libibverbs Loader & Resource Cleanup (OsAPIGnuLinux64RdmaInit.cpp)
bool EnsureVerbsLoaded();

RdmaAbi::VerbsFunctionTable* GetVerbsTable();

void DestroyRdmaEndpoint(IoUringEndpointState* St);

//---------------------------------
// RDMA Queue-Pair Handshake & State Machine (OsAPIGnuLinux64RdmaHandshake.cpp)
bool TryCreateRdmaEndpoint(OsAPI::NetSocket ConnectedSock, OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St);

//---------------------------------
// Zero-Syscall RDMA Data Path (OsAPIGnuLinux64RdmaOps.cpp)
bool RdmaPostSend(OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St, uint32_t Bytes);

bool RdmaPostRecv(OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St, uint32_t ExpectedBytes);

int32_t RdmaPollSend(IoUringEndpointState* St);

int32_t RdmaPollRecv(OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St, void* OutBuffer, uint32_t ExpectedBytes);

//---------------------------------
// Enables TCP_NODELAY and switches the socket file descriptor to non-blocking mode
inline void ConfigureLowLatencySocket(int Fd)
{
    int NoDelay = 1; // Integer option value (1) enabling TCP_NODELAY on the socket

    setsockopt(Fd, IPPROTO_TCP, TCP_NODELAY, &NoDelay, sizeof(NoDelay));

    int Flags = fcntl(Fd, F_GETFL, 0); // Socket or io_uring atomic status flags bitmask

    if (Flags >= 0)
    {
        fcntl(Fd, F_SETFL, Flags | O_NONBLOCK);
    }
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

//---------------------------------
// Reaps completed io_uring CQE entries from user-space shared memory without syscalls
inline void DrainCqRing(IoUringEndpointState* St)
{
    uint32_t Head = __atomic_load_n(St->CqHead, __ATOMIC_RELAXED); // Atomic consumer ring-buffer head cursor
    uint32_t Tail = __atomic_load_n(St->CqTail, __ATOMIC_ACQUIRE); // Atomic producer ring-buffer tail cursor

    while (Head != Tail)
    {
        const struct io_uring_cqe* Cqe = &St->Cqes[Head & (*St->CqMask)]; // Pointer to next unconsumed Completion Queue Entry at CqHead

        if (Cqe->user_data == kUserDataSendTag)
        {
            St->SendCompleted = true;
            St->SendResult    = Cqe->res;
        }

        else if (Cqe->user_data == kUserDataRecvTag)
        {
            St->RecvCompleted = true;
            St->RecvResult    = Cqe->res;
        }

        Head++;
    }

    __atomic_store_n(St->CqHead, Head, __ATOMIC_RELEASE);
}

//---------------------------------
// Appends a pre-registered buffer SQE to the io_uring submission ring and wakes SQPOLL if idle
inline bool SubmitFixedSqe
(
    IoUringEndpointState* St, // Memory-mapped io_uring endpoint state
    int SockFd,               // Connected non-blocking TCP socket descriptor
    uint8_t Opcode,           // io_uring submission opcode (READ_FIXED / WRITE_FIXED)
    uint16_t BufIndex,        // Registered fixed-buffer slot index (0 = send, 1 = recv)
    void* Addr,               // Buffer slice start address within registered region
    uint32_t Len,             // Transfer byte length for this SQE
    uint64_t UserData         // 64-bit completion tag identifying send vs. receive
)
{
    uint32_t Tail  = __atomic_load_n(St->SqTail, __ATOMIC_RELAXED); // Atomic producer ring-buffer tail cursor
    uint32_t Index = Tail & (*St->SqMask);                          // Zero-based  element index

    struct io_uring_sqe* Sqe = &St->Sqes[Index]; // Pointer to target io_uring Submission Queue Entry slot

    uint8_t* Raw = reinterpret_cast<uint8_t*>(Sqe); // Byte-granular pointer for zero-initializing POD structures

    for (size_t i = 0; i < sizeof(struct io_uring_sqe); i++) // Grid column or primary loop iteration index
    {
        Raw[i] = 0;
    }

    Sqe->opcode    = Opcode;
    Sqe->fd        = SockFd;
    Sqe->addr      = reinterpret_cast<uint64_t>(Addr);
    Sqe->len       = Len;
    Sqe->buf_index = BufIndex;
    Sqe->user_data = UserData;

    St->SqArray[Index] = Index;
    __atomic_store_n(St->SqTail, Tail + 1U, __ATOMIC_RELEASE);

    uint32_t Flags = __atomic_load_n(St->SqFlags, __ATOMIC_ACQUIRE); // Socket or io_uring atomic status flags bitmask

    if ((Flags & IORING_SQ_NEED_WAKEUP) != 0)
    {
        syscall(__NR_io_uring_enter, St->RingFd, 1U, 0U, IORING_ENTER_SQ_WAKEUP, nullptr, 0);
    }

    return true;
}
} // namespace GnuLinuxNetInternal

#endif

#endif
