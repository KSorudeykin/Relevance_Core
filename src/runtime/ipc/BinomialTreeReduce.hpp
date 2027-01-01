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
// Architectural Layer: Reusable O(log2 N) Binomial Tree Cluster Collective Reduce
// Purpose: Reduces any trivially copyable payload type across N cluster ranks in ceil(log2 N) hops with handshake ACKs.

#ifndef BINOMIAL_TREE_REDUCE_HPP
#define BINOMIAL_TREE_REDUCE_HPP

#include "NetRingChannel.hpp"

// Composite Binomial Tree Reduce type definition
class BinomialTreeReduce
{
private:
    // Binomial tree reduction wire packet wrapping sender rank, step mask, and payload
    template <typename PayloadType> struct WireEnvelope
    {
        uint32_t SenderRank; // Rank ID of the peer that transmitted this binomial tree envelope
        uint32_t StepMask;   // Power-of-two binomial tree step bitmask (1, 2, 4, ...)

        PayloadType Data; // Stored message payload inside the ring buffer slot
    };

public:
    //---------------------------------
    // Reduces InOutValue up a binomial tree to Rank 0 using CombineFn(Acc, ChildVal).
    // On completion, Rank 0 holds the global reduced result in *InOutValue.
    template <typename PayloadType, typename CombineFn> static bool ReduceToRoot
    (
        uint32_t RankId,            // Zero-based distributed cluster rank identifier
        uint32_t RankCount,         // Total number of ranks participating in the cluster
        uint16_t BaseReductionPort, // Base TCP port offset for binomial tree reduction
        const char* ParentPeerIp,   // IPv4 address string of the binomial tree parent rank
        uint32_t TimeoutMs,         // Maximum wait timeout duration in milliseconds
        PayloadType* InOutValue,    // Input local value updated with reduced result on Rank 0
        CombineFn Combine           // Binary associative reduction functor combining two values
    )
    {
        if (InOutValue == nullptr || RankCount == 0U)
        {
            return false;
        }

        uint16_t MyReducePort =
            static_cast<uint16_t>(BaseReductionPort + RankId); // TCP port bound by this rank for binomial tree reduction

        OsAPI::NetSocket ReduceListen = OsAPI::NetListenTcp(MyReducePort); // Non-blocking TCP listening socket accepting child reductions

        if (ReduceListen == OsAPI::InvalidNetSocket)
        {
            return false;
        }

        PayloadType Acc = *InOutValue; // Loop accumulator preventing dead-code elimination

        for (uint32_t StepMask = 1U; StepMask < RankCount;
             StepMask <<= 1U) // Power-of-two distance mask doubling at each O(log2 N) tree step
        {
            if ((RankId & StepMask) != 0U)
            {
                uint32_t ParentRank = RankId ^ StepMask; // Parent rank ID (RankId ^ StepMask) receiving this rank partial sum

                uint16_t ParentPort =
                    static_cast<uint16_t>(BaseReductionPort + ParentRank); // Target TCP port of parent rank in binomial reduction tree

                uint64_t Deadline =
                    OsAPI::GetMonotonicMicroseconds() + (static_cast<uint64_t>(TimeoutMs) * 1000ULL); // Monotonic retry deadline

                bool SentOk = false; // True when binomial tree send and parent ACK both succeed

                while (!SentOk && OsAPI::GetMonotonicMicroseconds() < Deadline)
                {
                    OsAPI::NetSocket ParentSock = OsAPI::NetConnectTcp(
                        ParentPeerIp, ParentPort, 2000U); // Connected TCP socket to binomial reduction tree parent rank

                    if (ParentSock == OsAPI::InvalidNetSocket)
                    {
                        OsAPI::SleepMilliseconds(5);
                        continue;
                    }

                    NetRingChannel<WireEnvelope<PayloadType>> UpChan; // Zero-syscall channel uploading partial reduction to ParentRank

                    if (!UpChan.InitializeRing(ParentSock))
                    {
                        OsAPI::NetCloseSocket(ParentSock);
                        OsAPI::SleepMilliseconds(5);
                        continue;
                    }

                    WireEnvelope<PayloadType> OutMsg = {RankId, StepMask,
                                                        Acc}; // Outgoing reduction envelope carrying RankId, StepMask, and Acc

                    WireEnvelope<PayloadType> AckMsg = {}; // Acknowledgment envelope received from ParentRank

                    SentOk = UpChan.Send(OutMsg) && UpChan.Receive(&AckMsg);

                    UpChan.Close();

                    if (!SentOk)
                    {
                        OsAPI::SleepMilliseconds(5);
                    }
                }

                OsAPI::NetCloseSocket(ReduceListen);

                return SentOk;
            }
            else
            {
                uint32_t ChildRank = RankId | StepMask; // Child rank ID (RankId | StepMask) sending its partial sum to us

                if (ChildRank < RankCount)
                {
                    OsAPI::NetSocket ChildSock =
                        OsAPI::NetAcceptConnected(ReduceListen, TimeoutMs); // Accepted TCP socket from binomial reduction tree child rank

                    if (ChildSock == OsAPI::InvalidNetSocket)
                    {
                        OsAPI::NetCloseSocket(ReduceListen);

                        return false;
                    }

                    NetRingChannel<WireEnvelope<PayloadType>> DownChan; // Zero-syscall channel receiving partial reduction from ChildRank

                    if (!DownChan.InitializeRing(ChildSock))
                    {
                        OsAPI::NetCloseSocket(ChildSock);
                        OsAPI::NetCloseSocket(ReduceListen);

                        return false;
                    }

                    WireEnvelope<PayloadType> ChildMsg = {};                     // Incoming reduction envelope received from ChildRank
                    WireEnvelope<PayloadType> AckMsg   = {RankId, StepMask, {}}; // Acknowledgment envelope sent back to unblock ChildRank

                    bool RecvOk = DownChan.Receive(&ChildMsg) &&
                                  DownChan.Send(AckMsg); // True when child reduction envelope receive and ACK both succeed

                    DownChan.Close();

                    if (!RecvOk)
                    {
                        OsAPI::NetCloseSocket(ReduceListen);

                        return false;
                    }

                    Acc = Combine(Acc, ChildMsg.Data);
                }
            }
        }

        OsAPI::NetCloseSocket(ReduceListen);

        *InOutValue = Acc; // In-out pointer holding local value updated with root sum

        return true;
    }
};

#endif
