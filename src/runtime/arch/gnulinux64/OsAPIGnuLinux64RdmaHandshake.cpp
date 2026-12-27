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
// Architectural Layer: GNU/Linux x86_64 RDMA Queue-Pair Handshake & State Transitions
// Purpose: Opens an active InfiniBand/RoCEv2 port, registers MRs, exchanges QPN/LID/GID over TCP, and transitions QP RESET->INIT->RTR->RTS.

#ifdef __linux__

#include "GnuLinuxNetInternal.hpp"

namespace
{
// Out-of-band TCP handshake packet exchanging RDMA LID, QPN, PSN, and GID
struct RdmaQpWireInfo
{
    uint32_t Magic;    // Magic cookie (0x52444D41 = RDMA) validating peer wire handshake
    uint16_t Lid;      // Local HCA port LID sent to peer during RDMA QP bootstrap
    uint16_t Reserved; // 16-bit alignment padding in RdmaQpWireInfo
    uint32_t Qpn;      // Local 24-bit Queue Pair Number sent to remote peer
    uint32_t Psn;      // Initial 24-bit Packet Sequence Number sent to remote peer
    uint8_t  Gid[16];  // 16-byte RoCEv2/InfiniBand GID sent to remote peer
};
constexpr uint32_t kRdmaHandshakeMagic = 0x52444D41U; // "RDMA"

//---------------------------------
// Exchanges RDMA Queue Pair numbers, LIDs, and GIDs over the bootstrap TCP connection
bool ExchangeWireBlocking(OsAPI::NetSocket Sock, const RdmaQpWireInfo* OutInfo, RdmaQpWireInfo* InInfo)
{
    const uint8_t* SendPtr = reinterpret_cast<const uint8_t*>(OutInfo); // Byte-granular pointer into outbound RDMA wire handshake packet
    uint8_t*       RecvPtr = reinterpret_cast<uint8_t*>(InInfo);        // Byte-granular pointer into inbound RDMA wire handshake packet

    uint32_t Sent  = 0;                                              // Cumulative bytes transmitted during blocking wire handshake
    uint32_t Recvd = 0;                                              // Cumulative bytes received during blocking wire handshake
    uint64_t Limit = OsAPI::GetMonotonicMicroseconds() + 2000000ULL; // Monotonic wall-clock timestamp in microseconds

    while (Sent < sizeof(RdmaQpWireInfo) || Recvd < sizeof(RdmaQpWireInfo))
    {
        if (Sent < sizeof(RdmaQpWireInfo))
        {
            int32_t Rc = OsAPI::NetSendNonBlocking(Sock, SendPtr + Sent,
                                                   sizeof(RdmaQpWireInfo) - Sent); // Return code from underlying OS or verbs API call

            if (Rc > 0)
            {
                Sent += static_cast<uint32_t>(Rc);
            }

            else if (Rc < 0)
            {
                return false;
            }
        }
        if (Recvd < sizeof(RdmaQpWireInfo))
        {
            int32_t Rc = OsAPI::NetRecvNonBlocking(Sock, RecvPtr + Recvd,
                                                   sizeof(RdmaQpWireInfo) - Recvd); // Return code from underlying OS or verbs API call

            if (Rc > 0)
            {
                Recvd += static_cast<uint32_t>(Rc);
            }

            else if (Rc < 0)
            {
                return false;
            }
        }
        if (OsAPI::GetMonotonicMicroseconds() >= Limit)
        {
            return false;
        }

        OsAPI::YieldHardwareThread();
    }

    return (InInfo->Magic == kRdmaHandshakeMagic);
}
} // namespace

namespace GnuLinuxNetInternal
{
//---------------------------------
// Opens an active InfiniBand/RoCEv2 HCA port and transitions a Reliable Connected QP to RTS
bool TryCreateRdmaEndpoint(OsAPI::NetSocket ConnectedSock, OsAPI::NetRingEndpoint* Endpoint, IoUringEndpointState* St)
{
    if (!EnsureVerbsLoaded())
    {
        return false;
    }

    RdmaAbi::VerbsFunctionTable* Verbs = GetVerbsTable(); // Dynamically loaded libibverbs function pointer table

    int32_t NumDevices = 0; // Number of InfiniBand/RoCEv2 HCA devices returned by ibv_get_device_list

    RdmaAbi::ibv_device** DevList = Verbs->ibv_get_device_list(&NumDevices); // Array of ibv_device pointers returned by ibv_get_device_list

    if (DevList == nullptr || NumDevices <= 0)
    {
        if (DevList != nullptr)
        {
            Verbs->ibv_free_device_list(DevList);
        }

        return false;
    }

    RdmaAbi::ibv_context* Ctx = Verbs->ibv_open_device(DevList[0]); // Open libibverbs HCA device context pointer

    Verbs->ibv_free_device_list(DevList);

    if (Ctx == nullptr)
    {
        return false;
    }

    RdmaAbi::ibv_port_attr PortAttr = {}; // Queried physical port state, MTU, and LID attributes

    if (Verbs->ibv_query_port(Ctx, 1U, &PortAttr) != 0 || PortAttr.state != RdmaAbi::IbvPortActive)
    {
        Verbs->ibv_close_device(Ctx);

        return false;
    }

    RdmaAbi::ibv_gid LocalGid = {}; // Local port GID entry 0 queried for RoCEv2 Global Route Header

    if (Verbs->ibv_query_gid != nullptr)
    {
        Verbs->ibv_query_gid(Ctx, 1U, 0, &LocalGid);
    }

    RdmaAbi::ibv_pd* Pd = Verbs->ibv_alloc_pd(Ctx); // Allocated InfiniBand Protection Domain handle

    if (Pd == nullptr)
    {
        Verbs->ibv_close_device(Ctx);

        return false;
    }

    int32_t MrFlags = RdmaAbi::IbvAccessLocalWrite | RdmaAbi::IbvAccessRemoteWrite |
                      RdmaAbi::IbvAccessRemoteRead; // Memory Region access flags (LocalWrite | RemoteWrite | RemoteRead)

    RdmaAbi::ibv_mr* SendMr = Verbs->ibv_reg_mr(Pd, Endpoint->SendBuffer, Endpoint->BufferCapacity,
                                                MrFlags); // Registered Memory Region handle for RDMA send buffer

    RdmaAbi::ibv_mr* RecvMr = Verbs->ibv_reg_mr(Pd, Endpoint->RecvBuffer, Endpoint->BufferCapacity,
                                                MrFlags); // Registered Memory Region handle for RDMA receive buffer

    RdmaAbi::ibv_cq* SendCq = Verbs->ibv_create_cq(Ctx, 16, nullptr, nullptr, 0); // Created RDMA Send Completion Queue handle
    RdmaAbi::ibv_cq* RecvCq = Verbs->ibv_create_cq(Ctx, 16, nullptr, nullptr, 0); // Created RDMA Receive Completion Queue handle

    if (SendMr == nullptr || RecvMr == nullptr || SendCq == nullptr || RecvCq == nullptr)
    {
        St->Rdma = {Ctx, Pd, SendMr, RecvMr, SendCq, RecvCq, nullptr, 0};
        DestroyRdmaEndpoint(St);

        return false;
    }

    RdmaAbi::ibv_qp_init_attr QpInit = {}; // Queue Pair creation attributes binding SendCq, RecvCq, and capacities

    QpInit.send_cq          = SendCq;
    QpInit.recv_cq          = RecvCq;
    QpInit.qp_type          = RdmaAbi::IbvQptRc;
    QpInit.cap.max_send_wr  = 8;
    QpInit.cap.max_recv_wr  = 8;
    QpInit.cap.max_send_sge = 1;
    QpInit.cap.max_recv_sge = 1;

    RdmaAbi::ibv_qp* Qp = Verbs->ibv_create_qp(Pd, &QpInit); // Created Reliable Connected RDMA Queue Pair handle

    if (Qp == nullptr)
    {
        St->Rdma = {Ctx, Pd, SendMr, RecvMr, SendCq, RecvCq, nullptr, 0};
        DestroyRdmaEndpoint(St);

        return false;
    }

    St->Rdma = {Ctx, Pd, SendMr, RecvMr, SendCq, RecvCq, Qp, 0};

    // 1. RESET -> INIT
    RdmaAbi::ibv_qp_attr InitAttr = {}; // Queue Pair attributes transitioning QP from RESET to INIT

    InitAttr.qp_state        = RdmaAbi::IbvQpsInit;
    InitAttr.pkey_index      = 0;
    InitAttr.port_num        = 1U;
    InitAttr.qp_access_flags = MrFlags;

    int32_t InitMask = RdmaAbi::IbvQpState | RdmaAbi::IbvQpPkeyIndex | RdmaAbi::IbvQpPort |
                       RdmaAbi::IbvQpAccessFlags; // Attribute bitmask for RESET -> INIT ibv_modify_qp call

    if (Verbs->ibv_modify_qp(Qp, &InitAttr, InitMask) != 0)
    {
        DestroyRdmaEndpoint(St);

        return false;
    }

    // 2. Out-of-band TCP exchange of QPN / LID / GID
    RdmaQpWireInfo LocalWire  = {}; // Outbound RDMA connection parameters sent over bootstrap TCP socket
    RdmaQpWireInfo RemoteWire = {}; // Inbound RDMA connection parameters received from remote peer

    LocalWire.Magic = kRdmaHandshakeMagic;
    LocalWire.Lid   = PortAttr.lid;
    LocalWire.Qpn   = Qp->qp_num;
    LocalWire.Psn   = (Qp->qp_num ^ 0x5A3CU) & 0xFFFFFFU;

    for (uint32_t i = 0; i < 16; i++) // Grid column or primary loop iteration index
    {
        LocalWire.Gid[i] = LocalGid.raw[i];
    }

    if (!ExchangeWireBlocking(ConnectedSock, &LocalWire, &RemoteWire))
    {
        DestroyRdmaEndpoint(St);

        return false;
    }

    // 3. INIT -> RTR (Ready To Receive)
    RdmaAbi::ibv_qp_attr RtrAttr = {}; // Queue Pair attributes transitioning QP from INIT to RTR

    RtrAttr.qp_state           = RdmaAbi::IbvQpsRtr;
    RtrAttr.path_mtu           = RdmaAbi::IbvMtu4096;
    RtrAttr.dest_qp_num        = RemoteWire.Qpn;
    RtrAttr.rq_psn             = RemoteWire.Psn;
    RtrAttr.max_dest_rd_atomic = 1;
    RtrAttr.min_rnr_timer      = 12;
    RtrAttr.ah_attr.dlid       = RemoteWire.Lid;
    RtrAttr.ah_attr.port_num   = 1U;

    if (RemoteWire.Lid == 0U)
    {
        RtrAttr.ah_attr.is_global     = 1U;
        RtrAttr.ah_attr.grh.hop_limit = 64U;

        for (uint32_t i = 0; i < 16; i++) // Grid column or primary loop iteration index
        {
            RtrAttr.ah_attr.grh.dgid.raw[i] = RemoteWire.Gid[i];
        }
    }

    int32_t RtrMask = RdmaAbi::IbvQpState | RdmaAbi::IbvQpAv | RdmaAbi::IbvQpPathMtu | RdmaAbi::IbvQpDestQpn | RdmaAbi::IbvQpRqPsn |
                      RdmaAbi::IbvQpMaxDestRdAtomic | RdmaAbi::IbvQpMinRnrTimer; // Attribute bitmask for INIT -> RTR ibv_modify_qp call

    // 4. RTR -> RTS (Ready To Send)
    RdmaAbi::ibv_qp_attr RtsAttr = {}; // Queue Pair attributes transitioning QP from RTR to RTS

    RtsAttr.qp_state      = RdmaAbi::IbvQpsRts;
    RtsAttr.timeout       = 14;
    RtsAttr.retry_cnt     = 7;
    RtsAttr.rnr_retry     = 7;
    RtsAttr.sq_psn        = LocalWire.Psn;
    RtsAttr.max_rd_atomic = 1;

    int32_t RtsMask = RdmaAbi::IbvQpState | RdmaAbi::IbvQpTimeout | RdmaAbi::IbvQpRetryCnt | RdmaAbi::IbvQpRnrRetry | RdmaAbi::IbvQpSqPsn |
                      RdmaAbi::IbvQpMaxQpRdAtomic; // Attribute bitmask for RTR -> RTS ibv_modify_qp call

    if (Verbs->ibv_modify_qp(Qp, &RtrAttr, RtrMask) != 0 || Verbs->ibv_modify_qp(Qp, &RtsAttr, RtsMask) != 0)
    {
        DestroyRdmaEndpoint(St);

        return false;
    }

    St->TransportMode           = kTransportRdma;
    Endpoint->ZeroSyscallActive = true;

    return true;
}
} // namespace GnuLinuxNetInternal

#endif
