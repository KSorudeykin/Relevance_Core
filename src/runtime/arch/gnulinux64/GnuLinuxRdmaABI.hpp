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
// Architectural Layer: GNU/Linux x86_64 Dynamic libibverbs (InfiniBand / RoCEv2) ABI Bindings
// Purpose: Declares minimal ibverbs structures and dlopen function pointers so RDMA hardware works without compile-time libibverbs-dev dependencies.

#ifndef GNULINUX_RDMA_ABI_HPP
#define GNULINUX_RDMA_ABI_HPP

#include <stddef.h>
#include <stdint.h>

#ifdef __linux__

namespace RdmaAbi
{
constexpr int32_t IbvAccessLocalWrite  = 1;         // IBV_ACCESS_LOCAL_WRITE permission flag enabling local HCA DMA writes
constexpr int32_t IbvAccessRemoteWrite = (1 << 1);  // IBV_ACCESS_REMOTE_WRITE permission flag enabling remote RDMA writes
constexpr int32_t IbvAccessRemoteRead  = (1 << 2);  // IBV_ACCESS_REMOTE_READ permission flag enabling remote RDMA reads
constexpr int32_t IbvQptRc             = 2;         // IBV_QPT_RC transport constant selecting Reliable Connected Queue Pair
constexpr int32_t IbvQpsReset          = 0;         // IBV_QPS_RESET initial Queue Pair state before port binding
constexpr int32_t IbvQpsInit           = 1;         // IBV_QPS_INIT Queue Pair state after port and PKey initialization
constexpr int32_t IbvQpsRtr            = 2;         // IBV_QPS_RTR Ready-to-Receive state after remote QPN/GID binding
constexpr int32_t IbvQpsRts            = 3;         // IBV_QPS_RTS Ready-to-Send operational Queue Pair state
constexpr int32_t IbvQpState           = (1 << 0);  // IBV_QP_STATE attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpCurState        = (1 << 1);  // IBV_QP_CUR_STATE attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpAccessFlags     = (1 << 4);  // IBV_QP_ACCESS_FLAGS attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpPkeyIndex       = (1 << 5);  // Zero-based IbvQpPkey element index
constexpr int32_t IbvQpPort            = (1 << 6);  // IBV_QP_PORT attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpQkey            = (1 << 7);  // IBV_QP_QKEY attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpAv              = (1 << 8);  // IBV_QP_AV attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpPathMtu         = (1 << 9);  // IBV_QP_PATH_MTU attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpTimeout         = (1 << 10); // IBV_QP_TIMEOUT attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpRetryCnt        = (1 << 11); // IBV_QP_RETRY_CNT attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpRnrRetry        = (1 << 12); // IBV_QP_RNR_RETRY attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpRqPsn           = (1 << 13); // IBV_QP_RQ_PSN attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpMaxQpRdAtomic   = (1 << 14); // IBV_QP_MAX_QP_RD_ATOMIC attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpMinRnrTimer     = (1 << 16); // IBV_QP_MIN_RNR_TIMER attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpSqPsn           = (1 << 17); // IBV_QP_SQ_PSN attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpMaxDestRdAtomic = (1 << 18); // IBV_QP_MAX_DEST_RD_ATOMIC attribute mask bit for ibv_modify_qp
constexpr int32_t IbvQpDestQpn         = (1 << 20); // IBV_QP_DEST_QPN attribute mask bit for ibv_modify_qp
constexpr int32_t IbvWrSend            = 2;         // IBV_WR_SEND work request opcode for two-sided channel send
constexpr int32_t IbvSendSignaled      = (1 << 1);  // IBV_SEND_SIGNALED flag requesting CQE generation on send completion
constexpr int32_t IbvWcSuccess         = 0;         // IBV_WC_SUCCESS completion status code indicating zero errors
constexpr int32_t IbvMtu4096           = 5;         // IBV_MTU_4096 path MTU enum value (4096-byte InfiniBand/RoCE frame)
constexpr int32_t IbvPortActive        = 4;         // IBV_PORT_ACTIVE physical link state indicating active fabric link

struct ibv_device;       // Forward-declared libibverbs HCA device descriptor
struct ibv_pd;           // Forward-declared libibverbs Protection Domain
struct ibv_cq;           // Forward-declared libibverbs Completion Queue
struct ibv_comp_channel; // Forward-declared libibverbs completion event channel

// 128-bit InfiniBand / RoCEv2 Global Identifier union
union ibv_gid
{
    uint8_t  raw[16];       // 16-byte big-endian Global Identifier byte representation
    uint64_t subnet_prefix; // 64-bit InfiniBand subnet prefix half of ibv_gid
};

// InfiniBand / RoCEv2 physical port state, MTU, LID, and link attributes
struct ibv_port_attr
{
    int32_t  state;           // Atomic execution lifecycle state (Ready, Running, Blocked, Finishing, Finished)
    int32_t  max_mtu;         // Maximum MTU supported by the physical HCA port
    int32_t  active_mtu;      // Currently negotiated active MTU on the physical HCA port
    int32_t  gid_tbl_len;     // Number of entries in the HCA port GID table
    uint32_t port_cap_flags;  // Hardware capability bitmask supported by this HCA port
    uint32_t max_msg_sz;      // Maximum single message payload size supported by this port
    uint32_t bad_pkey_cntr;   // Counter of received packets with invalid Partition Keys
    uint32_t qkey_viol_cntr;  // Counter of received packets with Q_Key violations
    uint16_t pkey_tbl_len;    // Number of entries in the HCA port Partition Key table
    uint16_t lid;             // 16-bit Local Identifier (LID) assigned by the Subnet Manager
    uint16_t sm_lid;          // 16-bit Local Identifier of the active Subnet Manager
    uint8_t  lmc;             // LID Mask Control bits encoding multi-path LID assignments
    uint8_t  max_vl_num;      // Maximum number of Virtual Lanes supported by this port
    uint8_t  sm_sl;           // Service Level used to communicate with the Subnet Manager
    uint8_t  subnet_timeout;  // Subnet propagation delay timeout exponent
    uint8_t  init_type_reply; // Initialization type reply flags from Subnet Manager
    uint8_t  active_width;    // Active physical link width multiplier (1x, 4x, 8x, 12x)
    uint8_t  active_speed;    // Active physical link signaling rate code
    uint8_t  phys_state;      // Physical port transceiver state (e.g. LinkUp)
    uint8_t  link_layer;      // Link-layer protocol type (InfiniBand vs. Ethernet RoCEv2)
    uint8_t  flags;           // Additional port attribute flags
    uint16_t port_cap_flags2; // Extended 16-bit port capability bitmask
};

// InfiniBand / RoCEv2 pinned Memory Region descriptor with local/remote keys
struct ibv_mr
{
    void*    context; // Owning ibv_context pointer associated with this Memory Region
    ibv_pd*  pd;      // Protection Domain owning this pinned Memory Region
    void*    addr;    // Socket address structure or numeric memory address
    size_t   length;  // String or buffer byte length
    uint32_t handle;  // Kernel verbs handle identifying this Memory Region
    uint32_t lkey;    // Local DMA access key (L_Key) passed in local ibv_sge descriptors
    uint32_t rkey;    // Remote DMA access key (R_Key) for remote RDMA operations
};

// InfiniBand / RoCEv2 Queue Pair work-request and scatter-gather capacities
struct ibv_qp_cap
{
    uint32_t max_send_wr;     // Maximum outstanding Send Work Requests in the Queue Pair
    uint32_t max_recv_wr;     // Maximum outstanding Receive Work Requests in the Queue Pair
    uint32_t max_send_sge;    // Maximum scatter-gather entries per Send Work Request
    uint32_t max_recv_sge;    // Maximum scatter-gather entries per Receive Work Request
    uint32_t max_inline_data; // Maximum payload bytes inlined directly inside a Send WQE
};

// InfiniBand / RoCEv2 Queue Pair creation attributes and CQ bindings
struct ibv_qp_init_attr
{
    void*      qp_context; // User-defined opaque context pointer attached to the Queue Pair
    ibv_cq*    send_cq;    // Completion Queue receiving Send Work Request completions
    ibv_cq*    recv_cq;    // Completion Queue receiving Receive Work Request completions
    void*      srq;        // Optional Shared Receive Queue pointer (nullptr for dedicated RQ)
    ibv_qp_cap cap;        // Requested Queue Pair depth and scatter-gather capacities
    int32_t    qp_type;    // Queue Pair transport type (IbvQptRc for Reliable Connected)
    int32_t    sq_sig_all; // Non-zero if every Send WR generates a Completion Queue Entry
};

// RoCEv2 Global Route Header (GRH) destination GID and hop-limit attributes
struct ibv_global_route
{
    ibv_gid  dgid;          // 128-bit destination Global Identifier for RoCEv2 routing
    uint32_t flow_label;    // 20-bit IPv6/RoCEv2 flow label for fabric ECMP hashing
    uint8_t  sgid_index;    // Local GID table index selected as source address
    uint8_t  hop_limit;     // IPv6/RoCEv2 packet hop-limit TTL value (64)
    uint8_t  traffic_class; // DSCP/Traffic Class byte for RoCEv2 PFC/ECN QoS
};

// InfiniBand / RoCEv2 Address Handle routing attributes (DLID, port, GRH)
struct ibv_ah_attr
{
    ibv_global_route grh;           // Global Route Header attributes used when is_global is non-zero
    uint16_t         dlid;          // Destination 16-bit InfiniBand Local Identifier (DLID)
    uint8_t          sl;            // 4-bit InfiniBand Service Level for QoS lane selection
    uint8_t          src_path_bits; // Source LID path offset bits when LMC is enabled
    uint8_t          static_rate;   // Maximum static rate injection cap (0 = full port speed)
    uint8_t          is_global;     // Non-zero when GRH routing is required (mandatory for RoCEv2)
    uint8_t          port_num;      // 1-based physical HCA port number bound to this Address Handle
};

// InfiniBand / RoCEv2 Queue Pair state-machine transition attributes
struct ibv_qp_attr
{
    int32_t     qp_state;            // Target Queue Pair state for ibv_modify_qp transition
    int32_t     cur_qp_state;        // Expected current Queue Pair state before transition
    int32_t     path_mtu;            // Negotiated path MTU enum (IbvMtu4096)
    int32_t     path_mig_state;      // Automatic Path Migration state
    uint32_t    qkey;                // 32-bit Q_Key for Datagram Queue Pairs (0 for RC)
    uint32_t    rq_psn;              // Starting 24-bit Receive Packet Sequence Number matching remote sq_psn
    uint32_t    sq_psn;              // Starting 24-bit Send Packet Sequence Number
    uint32_t    dest_qp_num;         // Remote peer 24-bit Queue Pair Number (QPN)
    int32_t     qp_access_flags;     // Remote RDMA read/write/atomic access permission flags
    ibv_qp_cap  cap;                 // Updated Queue Pair capacity limits
    ibv_ah_attr ah_attr;             // Primary destination Address Handle routing attributes
    ibv_ah_attr alt_ah_attr;         // Alternate path Address Handle attributes for failover
    uint16_t    pkey_index;          // Primary Partition Key table index (0)
    uint16_t    alt_pkey_index;      // Alternate Partition Key table index
    uint8_t     en_sqd_async_notify; // Non-zero to request async event when SQ drained
    uint8_t     sq_draining;         // Read-only flag indicating Send Queue is currently draining
    uint8_t     max_rd_atomic;       // Max outstanding outbound RDMA Read/Atomic operations
    uint8_t     max_dest_rd_atomic;  // Max concurrent inbound RDMA Read/Atomic responder resources
    uint8_t     min_rnr_timer;       // Minimum Receiver-Not-Ready (RNR) NAK retry timer exponent
    uint8_t     port_num;            // 1-based physical HCA port number
    uint8_t     timeout;             // Local ACK timeout exponent (4.096 us * 2^timeout)
    uint8_t     retry_cnt;           // Hardware transport retry count before raising path error (7)
    uint8_t     rnr_retry;           // Receiver-Not-Ready retry count (7 = infinite RNR retries)
    uint8_t     alt_port_num;        // Alternate physical port number for path migration
    uint8_t     alt_timeout;         // Alternate path local ACK timeout exponent
    uint32_t    rate_limit;          // Hardware packet pacing rate limit in kbps
};

// InfiniBand / RoCEv2 scatter-gather DMA buffer entry (addr, length, lkey)
struct ibv_sge
{
    uint64_t addr;   // Socket address structure or numeric memory address
    uint32_t length; // String or buffer byte length
    uint32_t lkey;   // Local Memory Region key (L_Key) authorizing HCA DMA access
};

// InfiniBand / RoCEv2 posted send work request descriptor
struct ibv_send_wr
{
    uint64_t     wr_id;           // Caller-assigned 64-bit Work Request ID echoed in ibv_wc
    ibv_send_wr* next;            // Intrusive singly-linked list pointer for run queues, sleep lists, and wait queues
    ibv_sge*     sg_list;         // Pointer to scatter-gather DMA descriptor array
    int32_t      num_sge;         // Number of valid entries in sg_list
    int32_t      opcode;          // Work request verb opcode (IbvWrSend)
    int32_t      send_flags;      // Send flags bitmask (IbvSendSignaled)
    uint32_t     imm_data;        // Optional 32-bit immediate data delivered in remote CQE
    uint64_t     wr_union_pad[4]; // ABI union padding matching RDMA/atomic/UD work request fields
};

// InfiniBand / RoCEv2 posted receive work request descriptor
struct ibv_recv_wr
{
    uint64_t     wr_id;   // Caller-assigned 64-bit Receive Work Request ID echoed in ibv_wc
    ibv_recv_wr* next;    // Intrusive singly-linked list pointer for run queues, sleep lists, and wait queues
    ibv_sge*     sg_list; // Pointer to receive scatter-gather DMA descriptor array
    int32_t      num_sge; // Number of valid entries in receive sg_list
};

// InfiniBand / RoCEv2 completion queue entry reporting status and byte length
struct ibv_wc
{
    uint64_t wr_id;          // 64-bit Work Request ID copied from the completed WR
    int32_t  status;         // Operation return status or completion code
    int32_t  opcode;         // Completed work request opcode
    uint32_t vendor_err;     // Vendor-specific hardware syndrome code on error
    uint32_t byte_len;       // Number of payload bytes transferred by the completed WR
    uint32_t imm_data;       // 32-bit immediate data in network byte order (if present)
    uint32_t qp_num;         // Local Queue Pair Number that generated this completion
    uint32_t src_qp;         // Remote source Queue Pair Number (for UD QPs)
    int32_t  wc_flags;       // Work completion flags (e.g. GRH present, immediate data)
    uint16_t pkey_index;     // Partition Key index of incoming packet
    uint16_t slid;           // Source LID of incoming packet
    uint8_t  sl;             // Service Level of incoming packet
    uint8_t  dlid_path_bits; // Destination LID path bits of incoming packet
};

// InfiniBand / RoCEv2 Queue Pair handle and local QPN identifier
struct ibv_qp
{
    void*    context;    // Owning ibv_context pointer for this Queue Pair
    void*    qp_context; // User-assigned Queue Pair context pointer
    ibv_pd*  pd;         // Protection Domain owning this Queue Pair
    ibv_cq*  send_cq;    // Bound Send Completion Queue pointer
    ibv_cq*  recv_cq;    // Bound Receive Completion Queue pointer
    void*    srq;        // Bound Shared Receive Queue pointer (if any)
    uint32_t handle;     // Kernel verbs handle for this Queue Pair
    uint32_t qp_num;     // 24-bit hardware Queue Pair Number exchanged during handshake
};

// InfiniBand / RoCEv2 fast-path verb function pointers (poll_cq, post_send, post_recv)
struct ibv_context_ops
{
    void* pad[11]; // ABI padding matching slow-path verb pointers in ibv_context_ops

    int32_t (*poll_cq)(ibv_cq* cq, int32_t num_entries, ibv_wc* wc); // poll_cq component field

    void* pad2[2]; // ABI padding separating poll_cq from post_send/post_recv

    int32_t (*post_send)(ibv_qp* qp, ibv_send_wr* wr, ibv_send_wr** bad_wr); // post_send component field
    int32_t (*post_recv)(ibv_qp* qp, ibv_recv_wr* wr, ibv_recv_wr** bad_wr); // post_recv component field
};

// InfiniBand / RoCEv2 open HCA device context
struct ibv_context
{
    ibv_device*     device; // Underlying HCA device descriptor pointer
    ibv_context_ops ops;    // Inline fast-path provider verb dispatch table
};

typedef ibv_device** (*FnGetDeviceList)(int32_t* num_devices);
typedef void (*FnFreeDeviceList)(ibv_device** list);
typedef ibv_context* (*FnOpenDevice)(ibv_device* device);
typedef int32_t (*FnCloseDevice)(ibv_context* context);
typedef int32_t (*FnQueryPort)(ibv_context* context, uint8_t port_num, ibv_port_attr* port_attr);
typedef int32_t (*FnQueryGid)(ibv_context* context, uint8_t port_num, int32_t index, ibv_gid* gid);
typedef ibv_pd* (*FnAllocPd)(ibv_context* context);
typedef int32_t (*FnDeallocPd)(ibv_pd* pd);
typedef ibv_mr* (*FnRegMr)(ibv_pd* pd, void* addr, size_t length, int32_t access);
typedef int32_t (*FnDeregMr)(ibv_mr* mr);
typedef ibv_cq* (*FnCreateCq)(ibv_context* context, int32_t cqe, void* cq_context, ibv_comp_channel* channel, int32_t comp_vector);
typedef int32_t (*FnDestroyCq)(ibv_cq* cq);
typedef ibv_qp* (*FnCreateQp)(ibv_pd* pd, ibv_qp_init_attr* qp_init_attr);
typedef int32_t (*FnModifyQp)(ibv_qp* qp, ibv_qp_attr* attr, int32_t attr_mask);
typedef int32_t (*FnDestroyQp)(ibv_qp* qp);

// Dynamically resolved libibverbs dlopen/dlsym function pointer table
struct VerbsFunctionTable
{
    void*            LibHandle;            // dlopen handle to libibverbs.so.1
    bool             Loaded;               // True once all required libibverbs symbols were resolved via dlsym
    FnGetDeviceList  ibv_get_device_list;  // Resolved ibv_get_device_list function pointer
    FnFreeDeviceList ibv_free_device_list; // Resolved ibv_free_device_list function pointer
    FnOpenDevice     ibv_open_device;      // Resolved ibv_open_device function pointer
    FnCloseDevice    ibv_close_device;     // Resolved ibv_close_device function pointer
    FnQueryPort      ibv_query_port;       // Resolved ibv_query_port function pointer
    FnQueryGid       ibv_query_gid;        // Resolved ibv_query_gid function pointer
    FnAllocPd        ibv_alloc_pd;         // Resolved ibv_alloc_pd function pointer
    FnDeallocPd      ibv_dealloc_pd;       // Resolved ibv_dealloc_pd function pointer
    FnRegMr          ibv_reg_mr;           // Resolved ibv_reg_mr function pointer
    FnDeregMr        ibv_dereg_mr;         // Resolved ibv_dereg_mr function pointer
    FnCreateCq       ibv_create_cq;        // Resolved ibv_create_cq function pointer
    FnDestroyCq      ibv_destroy_cq;       // Resolved ibv_destroy_cq function pointer
    FnCreateQp       ibv_create_qp;        // Resolved ibv_create_qp function pointer
    FnModifyQp       ibv_modify_qp;        // Resolved ibv_modify_qp function pointer
    FnDestroyQp      ibv_destroy_qp;       // Resolved ibv_destroy_qp function pointer
};

} // namespace RdmaAbi

#endif

#endif
