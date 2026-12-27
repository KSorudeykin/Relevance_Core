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
// Architectural Layer: Reusable 2D Cartesian Torus Cluster Mesh (RDMA / io_uring / RIO)
// Purpose: Establishes deadlock-free North/South and East/West sockets and zero-syscall NetRingEndpoints for any Px x Py distributed workload.

#ifndef CARTESIAN_TORUS_MESH_HPP
#define CARTESIAN_TORUS_MESH_HPP

#include "NetRingChannel.hpp"

// Topology dimensions, port bases, packet size, and peer IPs for CartesianTorusMesh
struct CartesianTorusConfig
{
    uint32_t    RankId;             // Zero-based distributed cluster rank identifier
    uint32_t    RankCount;          // Total number of ranks in the 2D Cartesian torus (Px * Py)
    uint32_t    Px;                 // Number of grid columns along the X dimension
    uint32_t    Py;                 // Number of grid rows along the Y dimension
    uint32_t    MaxPacketBytes;     // Maximum halo packet payload size in bytes per ring buffer
    uint32_t    TimeoutMs;          // Maximum wait timeout in milliseconds
    uint16_t    BaseNorthSouthPort; // Base TCP port offset for North/South neighbor connections
    uint16_t    BaseEastWestPort;   // Base TCP port offset for East/West neighbor connections
    const char* NorthPeerIp;        // IPv4 address string of the North neighbor rank
    const char* EastPeerIp;         // IPv4 address string of the East neighbor rank
};

// Manages 4-way N/S/E/W TCP sockets and zero-syscall NetRingEndpoints for a 2D torus
class CartesianTorusMesh
{
private:
    uint32_t               Px;        // Stored 2D Cartesian grid width (Px)
    uint32_t               Py;        // Stored 2D Cartesian grid height (Py)
    OsAPI::NetSocket       NorthSock; // Connected TCP socket to North neighbor
    OsAPI::NetSocket       SouthSock; // Connected TCP socket to South neighbor
    OsAPI::NetSocket       EastSock;  // Connected TCP socket to East neighbor
    OsAPI::NetSocket       WestSock;  // Connected TCP socket to West neighbor
    OsAPI::NetRingEndpoint NorthRing; // Zero-syscall NetRingEndpoint bound to NorthSock
    OsAPI::NetRingEndpoint SouthRing; // Zero-syscall NetRingEndpoint bound to SouthSock
    OsAPI::NetRingEndpoint EastRing;  // Zero-syscall NetRingEndpoint bound to EastSock
    OsAPI::NetRingEndpoint WestRing;  // Zero-syscall NetRingEndpoint bound to WestSock

public:
    int Connect(const CartesianTorusConfig& Config);

    void Destroy();

    const OsAPI::NetRingEndpoint& GetNorthEndpoint() const
    {
        return this->NorthRing;
    }

    const OsAPI::NetRingEndpoint& GetSouthEndpoint() const
    {
        return this->SouthRing;
    }

    const OsAPI::NetRingEndpoint& GetEastEndpoint() const
    {
        return this->EastRing;
    }

    const OsAPI::NetRingEndpoint& GetWestEndpoint() const
    {
        return this->WestRing;
    }
};

#endif
