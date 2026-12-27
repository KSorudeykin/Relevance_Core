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
// Architectural Layer: Reusable 2D Cartesian Torus Cluster Mesh Implementation
// Purpose: Connects even/odd staggered TCP peer pairs and binds zero-syscall RDMA / io_uring / RIO endpoints.

#include "CartesianTorusMesh.hpp"

//---------------------------------
// Establishes staggered N/S and E/W TCP peer connections and initializes zero-syscall rings
int CartesianTorusMesh::Connect(const CartesianTorusConfig& Config)
{
    this->Px        = Config.Px;
    this->Py        = Config.Py;
    this->NorthSock = OsAPI::InvalidNetSocket;
    this->SouthSock = OsAPI::InvalidNetSocket;
    this->EastSock  = OsAPI::InvalidNetSocket;
    this->WestSock  = OsAPI::InvalidNetSocket;
    this->NorthRing = {};
    this->SouthRing = {};
    this->EastRing  = {};
    this->WestRing  = {};

    uint32_t TileX      = Config.RankId % Config.Px;        // Zero-based X tile coordinate (RankId mod Px) in the 2D torus
    uint32_t TileY      = Config.RankId / Config.Px;        // Zero-based Y tile coordinate (RankId / Px) in the 2D torus
    uint32_t NorthTileY = (TileY + 1U) % Config.Py;         // Wrapped North neighbor Y coordinate ((TileY + 1) mod Py)
    uint32_t NorthRank  = (NorthTileY * Config.Px) + TileX; // Rank ID of the North (+Y) neighbor on the 2D torus
    uint32_t EastTileX  = (TileX + 1U) % Config.Px;         // Wrapped East neighbor X coordinate ((TileX + 1) mod Px)
    uint32_t EastRank   = (TileY * Config.Px) + EastTileX;  // Rank ID of the East (+X) neighbor on the 2D torus

    // 1. Establish North / South Torus Links (when Py > 1)
    if (this->Py > 1U)
    {
        uint16_t MySouthListenPort =
            static_cast<uint16_t>(Config.BaseNorthSouthPort + Config.RankId); // Local TCP port bound for incoming South neighbor connection

        uint16_t NorthTargetPort = static_cast<uint16_t>(Config.BaseNorthSouthPort + NorthRank); // Remote TCP port of North neighbor rank

        OsAPI::NetSocket SouthListen =
            OsAPI::NetListenTcp(MySouthListenPort); // Non-blocking TCP listening socket accepting South torus neighbor

        if (SouthListen == OsAPI::InvalidNetSocket)
        {
            return 2;
        }

        OsAPI::SleepMilliseconds(20);

        if ((TileY & 1U) == 0U)
        {
            this->NorthSock = OsAPI::NetConnectTcp(Config.NorthPeerIp, NorthTargetPort, Config.TimeoutMs);
            this->SouthSock = OsAPI::NetAcceptConnected(SouthListen, Config.TimeoutMs);
        }
        else
        {
            this->SouthSock = OsAPI::NetAcceptConnected(SouthListen, Config.TimeoutMs);
            this->NorthSock = OsAPI::NetConnectTcp(Config.NorthPeerIp, NorthTargetPort, Config.TimeoutMs);
        }

        OsAPI::NetCloseSocket(SouthListen);

        if (this->SouthSock == OsAPI::InvalidNetSocket || this->NorthSock == OsAPI::InvalidNetSocket)
        {
            this->Destroy();

            return 3;
        }

        if (!OsAPI::NetRingCreate(this->NorthSock, Config.MaxPacketBytes, &this->NorthRing) ||
            !OsAPI::NetRingCreate(this->SouthSock, Config.MaxPacketBytes, &this->SouthRing))
        {
            this->Destroy();

            return 4;
        }
    }

    // 2. Establish East / West Torus Links (when Px > 1)
    if (this->Px > 1U)
    {
        uint16_t MyWestListenPort =
            static_cast<uint16_t>(Config.BaseEastWestPort + Config.RankId); // Local TCP port bound for incoming West neighbor connection

        uint16_t EastTargetPort = static_cast<uint16_t>(Config.BaseEastWestPort + EastRank); // Remote TCP port of East neighbor rank

        OsAPI::NetSocket WestListen =
            OsAPI::NetListenTcp(MyWestListenPort); // Non-blocking TCP listening socket accepting West torus neighbor

        if (WestListen == OsAPI::InvalidNetSocket)
        {
            this->Destroy();

            return 2;
        }

        OsAPI::SleepMilliseconds(20);

        if ((TileX & 1U) == 0U)
        {
            this->EastSock = OsAPI::NetConnectTcp(Config.EastPeerIp, EastTargetPort, Config.TimeoutMs);
            this->WestSock = OsAPI::NetAcceptConnected(WestListen, Config.TimeoutMs);
        }
        else
        {
            this->WestSock = OsAPI::NetAcceptConnected(WestListen, Config.TimeoutMs);
            this->EastSock = OsAPI::NetConnectTcp(Config.EastPeerIp, EastTargetPort, Config.TimeoutMs);
        }

        OsAPI::NetCloseSocket(WestListen);

        if (this->WestSock == OsAPI::InvalidNetSocket || this->EastSock == OsAPI::InvalidNetSocket)
        {
            this->Destroy();

            return 3;
        }

        if (!OsAPI::NetRingCreate(this->EastSock, Config.MaxPacketBytes, &this->EastRing) ||
            !OsAPI::NetRingCreate(this->WestSock, Config.MaxPacketBytes, &this->WestRing))
        {
            this->Destroy();

            return 4;
        }
    }

    return 0;
}


//---------------------------------
// Tears down zero-syscall network rings, closes peer sockets, and releases OS handles
void CartesianTorusMesh::Destroy()
{
    if (this->NorthRing.SendBuffer != nullptr)
    {
        OsAPI::NetRingDestroy(&this->NorthRing);
    }

    if (this->SouthRing.SendBuffer != nullptr)
    {
        OsAPI::NetRingDestroy(&this->SouthRing);
    }

    if (this->EastRing.SendBuffer != nullptr)
    {
        OsAPI::NetRingDestroy(&this->EastRing);
    }

    if (this->WestRing.SendBuffer != nullptr)
    {
        OsAPI::NetRingDestroy(&this->WestRing);
    }

    if (this->NorthSock != OsAPI::InvalidNetSocket)
    {
        OsAPI::NetCloseSocket(this->NorthSock);
        this->NorthSock = OsAPI::InvalidNetSocket;
    }
    if (this->SouthSock != OsAPI::InvalidNetSocket)
    {
        OsAPI::NetCloseSocket(this->SouthSock);
        this->SouthSock = OsAPI::InvalidNetSocket;
    }
    if (this->EastSock != OsAPI::InvalidNetSocket)
    {
        OsAPI::NetCloseSocket(this->EastSock);
        this->EastSock = OsAPI::InvalidNetSocket;
    }
    if (this->WestSock != OsAPI::InvalidNetSocket)
    {
        OsAPI::NetCloseSocket(this->WestSock);
        this->WestSock = OsAPI::InvalidNetSocket;
    }
}
