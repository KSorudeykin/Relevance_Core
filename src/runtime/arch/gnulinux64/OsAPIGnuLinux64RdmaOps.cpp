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
// Architectural Layer: GNU/Linux x86_64 Kernel-Bypass RDMA Data Path
// Purpose: Executes zero-syscall ibv_post_send, ibv_post_recv, and ibv_poll_cq operations on pinned Memory Regions.

#ifdef __linux__

#include "GnuLinuxNetInternal.hpp"

namespace GnuLinuxNetInternal
{
//---------------------------------
// Posts a zero-syscall ibv_post_send work request from the pinned send Memory Region
bool RdmaPostSend(OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St, uint32_t Bytes)
{
    RdmaAbi::ibv_sge Sge = {// Scatter-gather DMA entry pointing to pinned SendBuffer
                            reinterpret_cast<uint64_t>(Endpoint->SendBuffer), Bytes, St->Rdma.SendMr->lkey};

    RdmaAbi::ibv_send_wr Wr = {}; // Signaled RDMA Send Work Request descriptor

    Wr.wr_id      = kUserDataSendTag;
    Wr.sg_list    = &Sge;
    Wr.num_sge    = 1;
    Wr.opcode     = RdmaAbi::IbvWrSend;
    Wr.send_flags = RdmaAbi::IbvSendSignaled;

    RdmaAbi::ibv_send_wr* BadWr = nullptr; // Output pointer receiving first rejected Send WR if ibv_post_send fails

    return (St->Rdma.Ctx->ops.post_send(St->Rdma.Qp, &Wr, &BadWr) == 0);
}

//---------------------------------
// Posts a zero-syscall ibv_post_recv work request into the pinned receive Memory Region
bool RdmaPostRecv(OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St, uint32_t ExpectedBytes)
{
    St->Rdma.RecvExpectedBytes = ExpectedBytes;

    RdmaAbi::ibv_sge Sge = {// Scatter-gather DMA entry pointing to pinned RecvBuffer
                            reinterpret_cast<uint64_t>(Endpoint->RecvBuffer), ExpectedBytes, St->Rdma.RecvMr->lkey};

    RdmaAbi::ibv_recv_wr Wr = {}; // RDMA Receive Work Request descriptor

    Wr.wr_id   = kUserDataRecvTag;
    Wr.sg_list = &Sge;
    Wr.num_sge = 1;

    RdmaAbi::ibv_recv_wr* BadWr = nullptr; // Output pointer receiving first rejected Receive WR if ibv_post_recv fails

    return (St->Rdma.Ctx->ops.post_recv(St->Rdma.Qp, &Wr, &BadWr) == 0);
}

//---------------------------------
// Polls the RDMA Send Completion Queue directly in user space via ibv_poll_cq
int32_t RdmaPollSend(IoUringEndpointState* St)
{
    RdmaAbi::ibv_wc Wc = {}; // Work Completion entry polled from SendCq

    int32_t Rc = St->Rdma.Ctx->ops.poll_cq(St->Rdma.SendCq, 1, &Wc); // Return code from underlying OS or verbs API call

    if (Rc < 0)
    {
        return -1;
    }

    if (Rc == 0)
    {
        return 0;
    }

    return (Wc.status == RdmaAbi::IbvWcSuccess) ? 1 : -1;
}

//---------------------------------
// Polls the RDMA Receive Completion Queue and copies received payload bytes to OutBuffer
int32_t RdmaPollRecv(OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St, void* OutBuffer, uint32_t ExpectedBytes)
{
    RdmaAbi::ibv_wc Wc = {}; // Work Completion entry polled from RecvCq

    int32_t Rc = St->Rdma.Ctx->ops.poll_cq(St->Rdma.RecvCq, 1, &Wc); // Return code from underlying OS or verbs API call

    if (Rc < 0)
    {
        return -1;
    }

    if (Rc == 0)
    {
        return 0;
    }

    if (Wc.status != RdmaAbi::IbvWcSuccess || Wc.byte_len < ExpectedBytes)
    {
        return -1;
    }

    CopyMemFast(OutBuffer, Endpoint->RecvBuffer, ExpectedBytes);

    return 1;
}
} // namespace GnuLinuxNetInternal

#endif
